# syntax=docker/dockerfile:1
# Multi-stage public WebGPU/WebGL2 WebAssembly engine image (host_web + strict TypeScript shell).
# Zero retail disc images, copyrighted media, or preconfigured sources.toml are bundled.
#
# Usage:
#   docker buildx build -f tools/web.Dockerfile -t openbof3-web .
#   docker run --rm -p 8080:8080 openbof3-web   # http://localhost:8080/ (GET /health)
#
# Downstream single-origin shells mount the static root side by side with other engines:
#   COPY --from=ghcr.io/raulcorreia7/openbof3-web:latest /public /opt/bof3-studio/engines/openbof3

ARG EMSDK_IMAGE=emscripten/emsdk:7.0.5
ARG STATIC_SERVER_IMAGE=ghcr.io/static-web-server/static-web-server:2

FROM --platform=$BUILDPLATFORM ${EMSDK_IMAGE} AS builder
WORKDIR /src

RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt/lists,sharing=locked \
    rm -f /etc/apt/apt.conf.d/docker-clean \
    && printf 'Binary::apt::APT::Keep-Downloaded-Packages "true";\n' > /etc/apt/apt.conf.d/keep-cache \
    && apt-get update \
    && apt-get install -y --no-install-recommends ninja-build python3-yaml

COPY web/package.json web/package-lock.json /src/web/
RUN --mount=type=cache,id=openbof3-web-npm-cache,target=/root/.npm \
    npm --prefix /src/web ci --no-audit --no-fund
ENV PATH="/src/web/node_modules/.bin:${PATH}"

COPY CMakeLists.txt CMakePresets.json LICENSE /src/
COPY cmake /src/cmake
COPY docs/notices/zstd.txt /src/docs/notices/zstd.txt
COPY engine /src/engine
COPY sdk /src/sdk
COPY hosts /src/hosts
COPY games /src/games
COPY third_party /src/third_party
COPY tools /src/tools
COPY web /src/web

# The wasm preset keeps its Emscripten system-library cache under build/.em_cache.
ARG CMAKE_BUILD_PARALLEL_LEVEL=4
RUN --mount=type=cache,id=openbof3-emscripten-cache,target=/src/build/.em_cache \
    emcc --version \
    && cmake --version \
    && emcmake cmake --preset wasm \
    && cmake --build --preset wasm --target host_web \
    && node web/smoke.ts \
    && npm --prefix /src/web run typecheck \
    && OUTDIR=/stage/public npm --prefix /src/web run build \
    && cp /src/build/wasm/web/host_web.js /src/build/wasm/web/host_web.wasm /src/build/wasm/web/zstd.txt /stage/public/ \
    && if [ -d /src/build/wasm/web/shaders ]; then cp -R /src/build/wasm/web/shaders /stage/public/; fi \
    && for asset in index.html styles.css app.js archive_extractor.js audio_worklet.js audio_worklet_processor.js dev_console.js disc_cache.js disc_worker.js embed.js handle_store.js input.js modal.js sources_loader.js touch_pad.js wasm_host.js webgpu_presenter.js host_web.js host_web.wasm; do \
         test -s "/stage/public/${asset}" || { echo "missing staged asset: ${asset}" >&2; exit 1; }; \
       done \
    && grep -q 'src="./host_web.js"' /stage/public/index.html \
    && grep -q 'src="./app.js"' /stage/public/index.html \
    && grep -q 'HEAPF32' /stage/public/host_web.js \
    && test ! -e /stage/public/sources.toml \
    && python3 /src/tools/check_release_assets.py /stage/public

FROM ${STATIC_SERVER_IMAGE}

LABEL org.opencontainers.image.title="openbof3-web" \
      org.opencontainers.image.description="Public static WebGPU/WebGL2 WebAssembly engine shell for OpenBOF (no disc images or game assets bundled)" \
      org.opencontainers.image.source="https://github.com/raulcorreia7/openbof3" \
      org.opencontainers.image.licenses="LicenseRef-MITNC-1.0"

COPY --from=builder /stage/public /public
COPY web/static-web-server.toml /etc/static-web-server/config.toml

ENV SERVER_CONFIG_FILE=/etc/static-web-server/config.toml
EXPOSE 8080

# The scratch runtime image contains no curl/wget; probe GET /health externally
# from your reverse proxy or orchestrator.
CMD ["--config-file", "/etc/static-web-server/config.toml"]
