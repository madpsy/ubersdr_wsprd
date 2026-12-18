export interface JttyOptions {
  /** Samples a symbol at 12 kHz: 240, 320, 384 (default: 31.25 baud) or 480 */
  nsps?: 240 | 320 | 384 | 480;
  /** The audio searched, Hz (default 200 and 2800) */
  nfa?: number;
  nfb?: number;
  /** The window searched first and most keenly, Hz: f0 +- ftol (default 1500 +- 50) */
  f0?: number;
  ftol?: number;
}

export interface JttyUpdate {
  /** The message's, the same in each of its updates (counting on across receptions) */
  id: number;
  /** Its latest frame's tone 0, audio Hz (to 0.1) */
  freq: number;
  /** Its first and its latest frame's sync, seconds from the reception's first sample */
  start: number;
  latest: number;
  /** Its first frame's SNR, dB in 2500 Hz */
  snr: number;
  /** growing; complete (its last frame came); expired (no frame for a while); ended (the reception ended first) */
  state: "growing" | "complete" | "expired" | "ended";
  /** As WSJT-X shows it, missed frames as " ... " */
  text: string;
}

export interface JttyDecoder {
  /** The next 12 kHz samples (Int16Array, or Float32Array -1..1): the updates they made, oldest first */
  push(samples: Int16Array | Float32Array): JttyUpdate[];
  /** The reception ended: each unfinished message's last update; the next samples start a new reception */
  end(): JttyUpdate[];
  /** Frees the decoder (embind) */
  delete(): void;
}

export interface JttyModule {
  JttyDecoder: new (options?: JttyOptions) => JttyDecoder;
}

export default function createJtty(moduleArg?: object): Promise<JttyModule>;
