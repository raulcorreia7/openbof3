# syntax=docker/dockerfile:1
# BuildKit-cached Ubuntu 24.04 development container for native and Emscripten builds.
# Mount persistent host volumes or BuildKit caches at /ccache and /var/cache/emscripten.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive \
    LANG=C.UTF-8 \
    CCACHE_DIR=/ccache \
    CCACHE_COMPRESS=1 \
    CCACHE_MAXSIZE=10G \
    EM_CACHE=/var/cache/emscripten

RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt/lists,sharing=locked \
    rm -f /etc/apt/apt.conf.d/docker-clean \
    && printf 'Binary::apt::APT::Keep-Downloaded-Packages "true";\n' > /etc/apt/apt.conf.d/keep-cache \
    && apt-get update \
    && apt-get install -y --no-install-recommends \
      build-essential \
      ca-certificates \
      ccache \
      cmake \
      git \
      lld \
      mold \
      ninja-build \
      pkg-config \
      python3 \
      python3-yaml \
      libdav1d-dev \
      libfreetype-dev \
      libglm-dev \
      libharfbuzz-dev \
      liblz4-dev \
      libopus-dev \
      libopusfile-dev \
      libsimdjson-dev \
      libspdlog-dev \
      libvorbis-dev \
      libzstd-dev \
      zlib1g-dev \
    && mkdir -p /ccache /var/cache/emscripten \
    && chmod 1777 /ccache /var/cache/emscripten

WORKDIR /src

# Warm-check toolchain and ensure BuildKit cache mount points are writable.
RUN --mount=type=cache,id=openbof3-ccache,target=/ccache \
    --mount=type=cache,id=openbof3-emscripten-cache,target=/var/cache/emscripten \
    ccache --version \
    && mold --version \
    && ld.lld --version \
    && ninja --version \
    && cmake --version
