import assert from "node:assert/strict";
import fs from "node:fs";
import test from "node:test";
import {
  DEFAULT_WEBGPU_SCENE_WGSL,
  probeWebGpuBackend,
  type WebGpuCanvasLike,
  type WebGpuInterfaceLike,
} from "../app.ts";
import {
  exportSaveFiles,
  fetchWithProgressAndCache,
  importSaveFile,
  parseAndValidateSourcesToml,
  parseSourceQueryParams,
  sha256Hex,
  type CacheStorageLike,
  type SaveVFS,
} from "../sources_loader.ts";

const examplePath = new URL("../sources.toml.example", import.meta.url);

test("sources.toml.example passes strict schema == 1 validation", () => {
  const text = fs.readFileSync(examplePath, "utf8");
  const cfg = parseAndValidateSourcesToml(text);
  assert.equal(cfg.schema, 1);
  assert.equal(cfg.disc.cache, "indexeddb");
  assert.deepEqual(cfg.saves, { backend: "idbfs", formats: ["mcr", "mcd", "srm", "modern"] });
  assert.deepEqual(cfg.runtime, {
    renderer: "webgl2",
    threads: 1,
    dev_mode: false,
    vanilla: false,
    locale: "en",
  });
});

test("rejects missing schema, wrong schema version, and string schema", () => {
  assert.throws(() => parseAndValidateSourcesToml('[runtime]\nrenderer = "webgl2"\n'), /schema/);
  assert.throws(() => parseAndValidateSourcesToml("schema = 2\n"), /schema/);
  assert.throws(() => parseAndValidateSourcesToml('schema = "1"\n'), /schema/);
});

test("validates full disc, mods, catalogs, saves, and runtime sections", () => {
  const validHash = "a".repeat(64);
  const cfg = parseAndValidateSourcesToml(`
schema = 1
[disc]
url = "https://example.invalid/disc.7z"
manifest = "https://example.invalid/manifest.json"
format = "7z"
entry_cue = "Sub/Game.cue"
extractor_wasm_url = "https://example.invalid/7zz.js"
sha256 = "${validHash}"
cache = "opfs"

[[mods]]
id = "hd-ui"
url = "./mods/hd-ui.zip"
sha256 = "${validHash}"
enabled = true

[[catalogs]]
id = "community"
url = "https://example.invalid/catalog.toml"
sha256 = "${validHash}"

[saves]
backend = "memfs"
formats = ["mcr", "modern"]

[runtime]
renderer = "webgpu"
threads = 4
dev_mode = true
vanilla = true
locale = "ja"
`);
  assert.equal(cfg.disc.cache, "opfs");
  assert.equal(cfg.disc.format, "7z");
  assert.equal(cfg.disc.entry_cue, "Sub/Game.cue");
  assert.equal(cfg.disc.extractor_wasm_url, "https://example.invalid/7zz.js");
  assert.equal(cfg.mods.length, 1);
  assert.equal(cfg.catalogs.length, 1);
  assert.equal(cfg.runtime.threads, 4);
  assert.equal(cfg.runtime.locale, "ja");
});

test("rejects bad sha256, forbidden URL schemes, invalid enums, and missing mod id", () => {
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[disc]\nsha256 = "NOTHEX"\n`),
    /64 lowercase hex/,
  );
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[disc]\nurl = "javascript:alert(1)"\n`),
    /disallowed scheme/,
  );
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[runtime]\nrenderer = "vulkan"\n`),
    /renderer/,
  );
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[saves]\nbackend = "disk"\n`),
    /saves\.backend/,
  );
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[saves]\nformats = ["exe"]\n`),
    /unsupported format/,
  );
  assert.throws(
    () => parseAndValidateSourcesToml(`schema = 1\n[[mods]]\nurl = "https://example.invalid/a.zip"\n`),
    /mods\[0\]\.id/,
  );
});

test("fetchWithProgressAndCache streams progress, caches hits, and rejects bad sha256", async () => {
  const payload = new TextEncoder().encode("synthetic-pack-bytes-123456");
  const expected = await sha256Hex(payload);

  const store = new Map<string, Uint8Array>();
  const cachesMock: CacheStorageLike = {
    async open() {
      return {
        async match(k: string) {
          const hit = store.get(k);
          if (!hit) return undefined;
          const copy = new Uint8Array(hit.byteLength);
          copy.set(hit);
          return new Response(copy.buffer);
        },
        async put(k: string, res: Response) {
          store.set(k, new Uint8Array(await res.arrayBuffer()));
        },
        async delete(k: string) {
          store.delete(k);
        },
      };
    },
  };

  let calls = 0;
  const fetchMock = async (): Promise<Response> => {
    calls += 1;
    const stream = new ReadableStream<Uint8Array>({
      start(controller) {
        controller.enqueue(payload.slice(0, 10));
        controller.enqueue(payload.slice(10));
        controller.close();
      },
    });
    return new Response(stream, {
      status: 200,
      headers: { "content-length": String(payload.byteLength) },
    });
  };

  const progress: Array<[number, number, boolean]> = [];
  const first = await fetchWithProgressAndCache({
    url: "https://example.invalid/test.zip",
    expectedSha256: expected,
    cacheMode: "cache-api",
    fetchImpl: fetchMock,
    cachesImpl: cachesMock,
    onProgress: (loaded, total, cached) => progress.push([loaded, total, cached]),
  });
  assert.equal(first.fromCache, false);
  assert.equal(calls, 1);
  assert.deepEqual(progress, [
    [10, payload.byteLength, false],
    [payload.byteLength, payload.byteLength, false],
  ]);

  const second = await fetchWithProgressAndCache({
    url: "https://example.invalid/test.zip",
    expectedSha256: expected,
    cacheMode: "cache-api",
    fetchImpl: fetchMock,
    cachesImpl: cachesMock,
  });
  assert.equal(second.fromCache, true);
  assert.equal(calls, 1);

  await assert.rejects(
    () =>
      fetchWithProgressAndCache({
        url: "https://example.invalid/corrupt.zip",
        expectedSha256: "0".repeat(64),
        cacheMode: "none",
        fetchImpl: fetchMock,
        cachesImpl: cachesMock,
      }),
    /SHA-256 mismatch/,
  );
});

test("save import and export support .mcr, .mcd, .srm, and modern saves", () => {
  const files = new Map<string, Uint8Array>();
  const dirs = new Set<string>();
  const fsMock: SaveVFS = {
    analyzePath(p: string) {
      return { exists: dirs.has(p) || files.has(p) };
    },
    mkdir(p: string) {
      dirs.add(p);
    },
    writeFile(p: string, bytes: Uint8Array) {
      files.set(p, bytes);
    },
    readFile(p: string) {
      const hit = files.get(p);
      if (!hit) throw new Error(`ENOENT: ${p}`);
      return hit;
    },
    readdir(p: string) {
      const prefix = `${p}/`;
      return [
        ".",
        "..",
        ...Array.from(files.keys())
          .filter((k) => k.startsWith(prefix))
          .map((k) => k.slice(prefix.length)),
      ];
    },
  };

  importSaveFile(fsMock, "card1.mcr", new Uint8Array([1, 2, 3]));
  importSaveFile(fsMock, "slot2.mcd", new Uint8Array([4, 5]));
  importSaveFile(fsMock, "retro.srm", new Uint8Array([6]));
  importSaveFile(fsMock, "modern.json", new Uint8Array([123, 125]));
  assert.throws(() => importSaveFile(fsMock, "bad.exe", new Uint8Array([0])), /Unsupported save/);

  const exported = exportSaveFiles(fsMock);
  assert.deepEqual(Object.keys(exported).sort(), ["card1.mcr", "modern.json", "retro.srm", "slot2.mcd"]);
  assert.deepEqual(exported["card1.mcr"], [1, 2, 3]);
});

test("supports folder format and validates source query parameters", () => {
  const cfg = parseAndValidateSourcesToml('schema = 1\n[disc]\nformat = "folder"\n');
  assert.equal(cfg.disc.format, "folder");

  assert.deepEqual(parseSourceQueryParams("?source=https://example.invalid/disc.7z"), {
    sourcesUrl: null,
    sourceUrl: "https://example.invalid/disc.7z",
  });
  assert.deepEqual(parseSourceQueryParams("?disc=./user/game.cue&sources=./sources.toml"), {
    sourcesUrl: "./sources.toml",
    sourceUrl: "./user/game.cue",
  });
  assert.throws(() => parseSourceQueryParams("?source=javascript:alert(1)"), /disallowed scheme/);
  assert.throws(() => parseSourceQueryParams("?sources=file:///etc/passwd"), /disallowed scheme/);
});

test("WebGPU/WGSL backend probes capability, renders projected vertices, and falls back to WebGL2", async () => {
  // 1. Falls back cleanly to WebGL2 when navigator.gpu is absent.
  const noGpu = await probeWebGpuBackend({ preferredRenderer: "auto", gpu: null, canvas: null });
  assert.equal(noGpu.backend, "webgl2");
  assert.equal(noGpu.wgslReady, false);
  assert.equal(noGpu.presenter, null);

  // 2. Respects explicit webgl2 override even when WebGPU is present.
  let submittedDraws = 0;
  let uploadedBytes = 0;
  let compiledWgsl = "";
  const mockGpu: WebGpuInterfaceLike = {
    getPreferredCanvasFormat: () => "bgra8unorm",
    async requestAdapter() {
      return {
        async requestDevice() {
          return {
            queue: {
              writeBuffer(_buf, _off, _data, _dataOff, size) {
                uploadedBytes += size ?? 0;
              },
              submit() {
                submittedDraws += 1;
              },
            },
            createShaderModule(desc) {
              compiledWgsl = desc.code;
              return {
                async getCompilationInfo() {
                  return { messages: [] };
                },
              };
            },
            createRenderPipeline() {
              return {};
            },
            createBuffer(desc) {
              return { size: desc.size, destroy() {} };
            },
            createCommandEncoder() {
              return {
                beginRenderPass() {
                  return {
                    setPipeline() {},
                    setVertexBuffer() {},
                    draw() {},
                    end() {},
                  };
                },
                finish() {
                  return {};
                },
              };
            },
          };
        },
      };
    },
  };
  const mockCanvas: WebGpuCanvasLike = {
    getContext(id) {
      assert.equal(id, "webgpu");
      return {
        configure() {},
        getCurrentTexture() {
          return { createView: () => ({}) };
        },
      };
    },
  };

  const forcedGl = await probeWebGpuBackend({ preferredRenderer: "webgl2", gpu: mockGpu, canvas: mockCanvas });
  assert.equal(forcedGl.backend, "webgl2");
  assert.equal(forcedGl.presenter, null);

  // 3. Selects WebGPU/WGSL when available and executes real render submission.
  const selected = await probeWebGpuBackend({ preferredRenderer: "webgpu", gpu: mockGpu, canvas: mockCanvas });
  assert.equal(selected.backend, "webgpu");
  assert.equal(selected.wgslReady, true);
  assert.ok(selected.presenter);
  assert.equal(compiledWgsl, DEFAULT_WEBGPU_SCENE_WGSL);
  const verts = new Float32Array(7 * 3);
  assert.equal(selected.presenter.render(verts, 3, [0.06, 0.09, 0.13, 1.0]), true);
  assert.equal(submittedDraws, 1);
  assert.equal(uploadedBytes, 3 * 28);
  selected.presenter.destroy();

  // 4. Falls back to WebGL2 cleanly on WGSL compilation error.
  const brokenGpu: WebGpuInterfaceLike = {
    getPreferredCanvasFormat: () => "bgra8unorm",
    async requestAdapter() {
      return {
        async requestDevice() {
          return {
            queue: { writeBuffer() {}, submit() {} },
            createShaderModule() {
              return {
                async getCompilationInfo() {
                  return { messages: [{ type: "error", message: "syntax error" }] };
                },
              };
            },
            createRenderPipeline() {
              return {};
            },
            createBuffer(desc) {
              return { size: desc.size, destroy() {} };
            },
            createCommandEncoder() {
              return {
                beginRenderPass() {
                  return { setPipeline() {}, setVertexBuffer() {}, draw() {}, end() {} };
                },
                finish() {
                  return {};
                },
              };
            },
          };
        },
      };
    },
  };
  const fallback = await probeWebGpuBackend({ preferredRenderer: "webgpu", gpu: brokenGpu, canvas: mockCanvas });
  assert.equal(fallback.backend, "webgl2");
  assert.equal(fallback.wgslReady, false);
  assert.match(fallback.reason, /wgsl-compile-error/);
});
