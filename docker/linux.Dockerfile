# The Linux build's image: Ubuntu 24.04 (glibc 2.39), so what it builds runs
# on Ubuntu 24.04, Debian 13 and newer, whatever the machine building it runs
# (build.sh --rjtty uses it when Docker is there).
FROM ubuntu:24.04
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends build-essential cmake pkg-config libfftw3-dev git ca-certificates binutils \
    && rm -rf /var/lib/apt/lists/*
