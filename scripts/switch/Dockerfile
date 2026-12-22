# docker build --network host -t ghcr.io/dragonflylee/devkita64:20261222 .

FROM devkitpro/toolchain-base

RUN dkp-pacman -Syu --noconfirm && \
    dkp-pacman -S --needed --noconfirm switch-dev && \
    dkp-pacman -S --needed --noconfirm dkp-meson-scripts switch-libjpeg-turbo switch-libass \
      switch-glm switch-mesa switch-libwebp switch-ntfs-3g switch-lwext4 && \
    curl -sL https://raw.githubusercontent.com/ouncebrew/ounce-devkit/main/install.sh | bash && \
    yes | dkp-pacman -Scc
