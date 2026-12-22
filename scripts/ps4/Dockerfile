# docker build --network host -t ghcr.io/dragonflylee/pacbrew:20261222 .

FROM ubuntu:24.04

RUN apt-get update && apt-get upgrade -y && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates curl wget git patch cmake make pkg-config zstd \
        libarchive-tools libgpgme11 pacman-package-manager && \
    apt-get clean && \
    rm -rf /var/lib/apt/lists/*

RUN printf '[pacbrew]\nServer = https://pacman.mydedibox.fr/pacbrew/packages/\n' >> /etc/pacman.conf && \
    pacman -Sy --noconfirm && \
    pacman -S --noconfirm ps4-openorbis ps4-openorbis-libass ps4-openorbis-sdl2 && \
    yes | pacman -Scc
