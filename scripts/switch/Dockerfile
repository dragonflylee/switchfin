# docker build --network host -t ghcr.io/dragonflylee/devkita64:20261222 .

FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends build-essential \
         ca-certificates wget git patch gnupg ninja-build fakeroot file sudo && \
    wget -U "dkp apt" -qO /etc/apt/trusted.gpg.d/devkitpro-pub.gpg https://apt.devkitpro.org/devkitpro-pub.gpg && \
    printf "deb http://deb.debian.org/debian bookworm-backports main" > /etc/apt/sources.list.d/bookworm-backports.list && \
    printf "deb https://apt.devkitpro.org stable main" > /etc/apt/sources.list.d/devkitpro.list && \
    apt-get update && apt-get install -y --no-install-recommends -t bookworm-backports cmake devkitpro-pacman && \
    dkp-pacman -Syu --noconfirm && yes | dkp-pacman -Scc && \
    rm -rf /var/lib/apt/lists/* /tmp/*

RUN dkp-pacman -S --needed --noconfirm switch-dev dkp-toolchain-vars dkp-meson-scripts && \
    dkp-pacman -S --needed --noconfirm switch-libjpeg-turbo switch-libass switch-glm switch-mesa \
      switch-dav1d switch-libssh2 switch-libwebp switch-ntfs-3g switch-lwext4 && \
    wget -qO- https://raw.githubusercontent.com/ouncebrew/ounce-devkit/main/install.sh | bash && \
    yes | dkp-pacman -Scc

ENV DEVKITPRO=/opt/devkitpro
ENV PATH=${DEVKITPRO}/tools/bin:$PATH