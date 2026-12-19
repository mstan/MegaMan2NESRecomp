# Build environment for SteamOS-compatible Linux builds of MegaMan2NESRecomp.
# Ubuntu 22.04 (glibc 2.35) is older than every SteamOS 3.x glibc, so binaries run there.
FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      software-properties-common ca-certificates curl wget git file xz-utils unzip \
      build-essential gcc-12 g++-12 ninja-build make pkg-config patchelf \
      python3.11 python3.11-venv python3.11-dev python3-pip \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxinerama-dev \
      libxxf86vm-dev libxss-dev libxkbcommon-dev libxfixes-dev libxtst-dev \
      libwayland-dev wayland-protocols libdecor-0-dev libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev \
      libdrm-dev libgbm-dev \
      libasound2-dev libpulse-dev libpipewire-0.3-dev libjack-jackd2-dev libsndio-dev \
      libudev-dev libdbus-1-dev libibus-1.0-dev libusb-1.0-0-dev \
      zlib1g-dev fuse libfuse2 imagemagick \
    && rm -rf /var/lib/apt/lists/*
RUN update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-12 120 --slave /usr/bin/g++ g++ /usr/bin/g++-12 \
 && update-alternatives --install /usr/bin/cc cc /usr/bin/gcc-12 120 \
 && update-alternatives --install /usr/bin/c++ c++ /usr/bin/g++-12 120 \
 && update-alternatives --install /usr/bin/python3 python3 /usr/bin/python3.11 120
RUN python3.11 -m pip install --no-cache-dir "cmake>=3.28,<4" pillow
# Recent SDL2 (Steam Deck controller support via HIDAPI, Wayland, PipeWire).
ARG SDL2_VER=2.32.10
RUN cd /tmp && curl -fL -o sdl.tgz https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VER}/SDL2-${SDL2_VER}.tar.gz \
 && tar xf sdl.tgz && cmake -S SDL2-${SDL2_VER} -B sdlb -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr/local -DSDL_STATIC=OFF -DSDL_SHARED=ON -DSDL_TEST=OFF \
      -DSDL_WAYLAND=ON -DSDL_X11=ON -DSDL_PIPEWIRE=ON -DSDL_PULSEAUDIO=ON -DSDL_ALSA=ON -DSDL_HIDAPI=ON \
 && cmake --build sdlb && cmake --install sdlb && ldconfig && rm -rf /tmp/*
WORKDIR /src
