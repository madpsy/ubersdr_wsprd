! WSJT-X 3.3.0-beta13's JTTY streaming receiver (lib/jtty/jtty_receive_context.f90,
! the jtty_rx_* calls the GUI makes through JttyDecoder.hpp), driven from WAV
! files as a live stream: the oracle for rjtty -0.
! Built by scripts/rjtty-oracle.sh, linked as WSJT-X links rjtty.
!
!   rjtty-stream-oracle nsps nfa nfb f0 ftol chunk file.wav [...]
!
! Each file is one reception (jtty_rx_begin: session = the file's number,
! grid origin 0, first search 0): its samples (a 44-byte header, then 16-bit
! samples at 12 kHz, as rjtty reads them) arrive `chunk` at a time and are
! kept from jtty_rx_next_required_sample on, as the GUI's history keeps
! them. After each chunk, jtty_rx_process runs one step at a time (max_steps
! 1) for as long as it performs one, and the updates are taken after every
! step, so what is printed does not depend on the chunk size: updates to one
! message within a take are merged by the receiver. At the end of the file,
! jtty_rx_end (reception ended) and a last take.
!
! One NDJSON line per update, as rjtty -0 prints them:
!   {"id":1,"freq":1507.6,"start":3.137,"latest":5.024,"snr":-12,"state":"growing","text":"RAN ALL NI"}
! state is growing, complete, expired or ended; text is the display text
! (jtty_rx_take_updates: missed frames as " ... ", trailing blanks dropped),
! with '"' escaped (the only character of JTTY's alphabet JSON needs escaped).
program rjtty_stream_oracle
  use iso_c_binding, only: c_int, c_int16_t, c_int64_t, c_float, c_double, c_char
  use jtty_receive_context
  implicit none

  integer, parameter :: CAPACITY = 64
  character(len=256) :: arg, fname
  integer :: nsps, nfa, nfb, chunk, nargs, ifile, nsamples, i, ios, unit
  real :: f0, ftol
  integer(c_int) :: handle, steps, ntaken
  integer(c_int16_t), allocatable :: audio(:), held(:)
  integer(c_int64_t) :: first_held, next_in, required, nheld
  character(kind=c_char) :: text(80*CAPACITY)
  integer(c_int64_t) :: ids(CAPACITY)
  real(c_float) :: freqs(CAPACITY)
  real(c_double) :: starts(CAPACITY), latest(CAPACITY)
  integer(c_int) :: terminals(CAPACITY), snrs(CAPACITY)
  character(len=44) :: header
  integer(8) :: fsize

  nargs = command_argument_count()
  if (nargs < 7) then
     write(*,'(a)') 'usage: rjtty-stream-oracle nsps nfa nfb f0 ftol chunk file.wav [...]'
     stop 1
  end if
  call get_command_argument(1, arg); read(arg,*) nsps
  call get_command_argument(2, arg); read(arg,*) nfa
  call get_command_argument(3, arg); read(arg,*) nfb
  call get_command_argument(4, arg); read(arg,*) f0
  call get_command_argument(5, arg); read(arg,*) ftol
  call get_command_argument(6, arg); read(arg,*) chunk
  if (chunk < 1) stop 'chunk must be at least 1'

  handle = jtty_rx_create()
  do ifile = 1, nargs - 6
     call get_command_argument(ifile + 6, fname)
     open(newunit=unit, file=fname, status='old', access='stream', iostat=ios)
     if (ios /= 0) then
        write(0,'(a)') 'rjtty-stream-oracle: cannot open '//trim(fname)
        stop 1
     end if
     inquire(unit=unit, size=fsize)
     nsamples = int(max(fsize - 44, 0_8) / 2)
     allocate(audio(nsamples))
     read(unit) header
     if (nsamples > 0) read(unit) audio
     close(unit)

     call jtty_rx_begin(handle, int(ifile, c_int64_t), 0_c_int64_t, 0_c_int64_t, int(nsps, c_int))
     allocate(held(0))
     first_held = 0
     next_in = 0
     do while (next_in < nsamples)
        ! the next chunk onto what is held
        nheld = min(int(chunk, c_int64_t), nsamples - next_in)
        held = [held, audio(next_in + 1 : next_in + nheld)]
        next_in = next_in + nheld
        do
           steps = jtty_rx_process(handle, held, int(size(held), c_int), first_held, &
                huge(0_c_int64_t), 1_c_int, int(nfa, c_int), int(nfb, c_int), &
                real(f0, c_float), real(ftol, c_float))
           call take_and_print()
           if (steps <= 0) exit
        end do
        if (steps < 0) then
           write(0,'(a,i0)') 'rjtty-stream-oracle: jtty_rx_process returned ', steps
           stop 1
        end if
        ! keep from the next sample the receiver needs on
        required = jtty_rx_next_required_sample(handle)
        if (required > first_held) then
           i = int(min(required - first_held, int(size(held), c_int64_t)))
           held = held(i + 1 :)
           first_held = first_held + i
        end if
     end do
     call jtty_rx_end(handle, 3_c_int)
     call take_and_print()
     deallocate(audio, held)
  end do
  call jtty_rx_destroy(handle)

contains

  subroutine take_and_print()
    integer :: k, j, n
    character(len=80) :: msg
    character(len=200) :: esc
    character(len=8) :: state
    character(len=32) :: f1, s1, l1, n1, i1
    do
       ntaken = jtty_rx_take_updates(handle, int(CAPACITY, c_int), text, ids, freqs, &
            starts, latest, terminals, snrs)
       do k = 1, ntaken
          do j = 1, 80
             msg(j:j) = text((k - 1) * 80 + j)
          end do
          esc = ''
          n = 0
          do j = 1, len_trim(msg)
             if (msg(j:j) == '"') then
                esc(n + 1 : n + 2) = '\"'
                n = n + 2
             else
                esc(n + 1 : n + 1) = msg(j:j)
                n = n + 1
             end if
          end do
          select case (terminals(k))
          case (0); state = 'growing'
          case (1); state = 'complete'
          case (2); state = 'expired'
          case default; state = 'ended'
          end select
          write(i1,'(i0)') ids(k)
          write(f1,'(f12.1)') freqs(k)
          write(s1,'(f14.3)') starts(k)
          write(l1,'(f14.3)') latest(k)
          write(n1,'(i0)') snrs(k)
          write(*,'(a)') '{"id":'//trim(i1)//',"freq":'//trim(adjustl(f1))//',"start":'// &
               trim(adjustl(s1))//',"latest":'//trim(adjustl(l1))//',"snr":'//trim(n1)// &
               ',"state":"'//trim(state)//'","text":"'//esc(1:n)//'"}'
       end do
       if (ntaken < CAPACITY) exit
    end do
  end subroutine take_and_print

end program rjtty_stream_oracle
