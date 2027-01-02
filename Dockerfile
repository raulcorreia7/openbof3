# syntax=docker/dockerfile:1
# Multi-stage cross-platform build image for OpenBOF using rolling latest compilers.
# Zero retail disc images or copyrighted game data are bundled.
#
# Usage:
#   docker buildx build --target linux-gcc --output type=local,dest=dist/linux-gcc .
#   docker buildx build --target linux-clang --output type=local,dest=dist/linux-clang .
#   docker buildx build --target linux-sdk --output type=local,dest=dist/linux-sdk .
#   docker buildx build --target wasm --output type=local,dest=dist/wasm .
#
# Windows x64 cross builds run on Linux with cmake/toolchains/mingw-w64-x86_64.cmake
# and the windows-mingw-release preset; they need a MinGW-w64 cross library sysroot
# (zlib, zstd, harfbuzz, freetype, SDL3, shaderc, dav1d, opus) on the build host.

FROM archlinux:base-devel AS linux-base
WORKDIR /src
ENV CCACHE_DIR=/var/cache/ccache \
    CCACHE_COMPRESS=1 \
    CCACHE_COMPRESSLEVEL=1 \
    CCACHE_NOHASHDIR=1

RUN --mount=type=cache,id=openbof-pacman-pkg,target=/var/cache/pacman/pkg,sharing=locked \
    pacman -Syu --noconfirm --needed \
      ccache \
      clang \
      cmake \
      dav1d \
      freetype2 \
      gcc \
      git \
      harfbuzz \
      lld \
      mold \
      ninja \
      opus \
      patchelf \
      pkgconf \
      python \
      python-yaml \
      sdl3 \
      shaderc \
      vulkan-headers \
      zlib \
      zstd \
    && rm -rf /var/lib/pacman/sync/* /usr/share/doc/* /usr/share/man/*

FROM linux-base AS linux-src
COPY CMakeLists.txt CMakePresets.json Makefile LICENSE README.md /src/
COPY cmake /src/cmake
COPY docs/notices /src/docs/notices
COPY engine /src/engine
COPY games /src/games
COPY hosts /src/hosts
COPY sdk /src/sdk
COPY third_party /src/third_party
COPY tools /src/tools
COPY web /src/web

FROM linux-src AS linux-gcc-build
RUN --mount=type=cache,id=openbof-ccache-linux-gcc,target=/var/cache/ccache \
    g++ --version \
    && cmake --version \
    && cmake --preset linux-release \
      -DENABLE_STRICT_WARNINGS=OFF \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    && python3 -B tools/package_linux.py build/linux-release /out --game --jobs "$(nproc)"

FROM scratch AS linux-gcc
COPY --from=linux-gcc-build /out/ /

FROM linux-src AS linux-clang-build
RUN --mount=type=cache,id=openbof-ccache-linux-clang,target=/var/cache/ccache \
    clang++ --version \
    && cmake --version \
    && CC=clang CXX=clang++ cmake --preset linux-release \
      -B build/linux-clang \
      -DENABLE_STRICT_WARNINGS=OFF \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    && python3 -B tools/package_linux.py build/linux-clang /out --game --jobs "$(nproc)"

FROM scratch AS linux-clang
COPY --from=linux-clang-build /out/ /

FROM linux-src AS linux-sdk-build
RUN --mount=type=cache,id=openbof-ccache-linux-sdk,target=/var/cache/ccache \
    cmake --preset linux-release \
      -B build/linux-sdk \
      -DENGINE_BUILD_BOF3=OFF \
      -DENGINE_BUILD_CLIENT=OFF \
      -DCMAKE_VERIFY_INTERFACE_HEADER_SETS=OFF \
      -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    && cmake --build build/linux-sdk --target host_headless -j "$(nproc)" \
    && cmake --install build/linux-sdk --component GameSDK --prefix /out

FROM scratch AS linux-sdk
COPY --from=linux-sdk-build /out/ /

FROM emscripten/emsdk:7.0.5 AS wasm-build
WORKDIR /src
RUN --mount=type=cache,id=openbof-apt-cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,id=openbof-apt-lists,target=/var/lib/apt/lists,sharing=locked \
    apt-get update \
    && apt-get install -y --no-install-recommends ninja-build
COPY CMakeLists.txt CMakePresets.json Makefile LICENSE README.md /src/
COPY cmake /src/cmake
COPY docs/notices/zstd.txt /src/docs/notices/zstd.txt
COPY engine /src/engine
COPY hosts /src/hosts
COPY sdk /src/sdk
COPY third_party /src/third_party
COPY tools /src/tools
COPY web /src/web
RUN cmake --preset wasm \
    && cmake --build --preset wasm -j "$(nproc)" \
    && mkdir -p /out \
    && cp -a build/wasm/bin/. /out/

FROM scratch AS wasm
COPY --from=wasm-build /out/ /
