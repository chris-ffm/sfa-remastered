# Older environment (glibc 2.35), so that the package runs on older systems too
FROM ubuntu:22.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates git g++-12 make pkg-config python3-pip \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxkbcommon-dev \
      libwayland-dev wayland-protocols libdecor-0-dev libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev libdrm-dev libgbm-dev \
      libasound2-dev libpulse-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev \
 && pip3 install --no-cache-dir "cmake==3.31.*" && rm -rf /var/lib/apt/lists/*
ENV CC=gcc-12 CXX=g++-12
