#!/usr/bin/env node
// Automated Node.js headless smoke test for WASM artifacts.
// Uses only synthetic in-memory pack data (zero retail data).

import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { createRequire } from "node:module";

interface HeadlessVmContext {
  console: Console;
  process: NodeJS.Process;
  Buffer: typeof Buffer;
  URL: typeof URL;
  TextDecoder: typeof TextDecoder;
  TextEncoder: typeof TextEncoder;
  setTimeout: typeof setTimeout;
  clearTimeout: typeof clearTimeout;
  setInterval: typeof setInterval;
  clearInterval: typeof clearInterval;
  WebAssembly: typeof WebAssembly;
  performance: Performance;
  crypto: Crypto;
  require: NodeRequire;
  __dirname: string;
  __filename: string;
  globalThis?: HeadlessVmContext;
  global?: HeadlessVmContext;
  FS?: {
    mkdir(path: string): void;
    writeFile(path: string, data: Uint8Array): void;
  };
  callMain?: (args: string[]) => number;
  Module: {
    wasmBinary: Buffer;
    noInitialRun: boolean;
    print: (line: unknown) => void;
    printErr: (line: unknown) => void;
    preRun: Array<() => void>;
    onRuntimeInitialized: () => void;
  };
}

interface WebSmokeStatus {
  backend: string;
  driver: string;
  ticks: number;
  entities?: number;
  actors?: number;
  phase?: string;
  vertices?: number;
  draw_calls?: number;
  digest?: string;
  packs_mounted: number;
  snapshot_ok: boolean;
  rewind_frames: number;
  input_mask: number;
}

interface WebSmokeModule {
  FS: {
    mkdir(path: string): void;
    writeFile(path: string, data: Uint8Array): void;
  };
  ccall(ident: string, returnType: string, argTypes: string[], args: unknown[]): number;
  UTF8ToString(ptr: number): string;
  _host_web_init?: (w: number, h: number) => number;
  _host_web_push_input?: (mask: number) => void;
  _host_web_step_ticks?: (ticks: number) => void;
  _host_web_sync_saves?: () => void;
  _host_web_status_json?: () => number;
  _host_web_shutdown?: () => void;
  _openbof_web_init?: (w: number, h: number) => number;
  _openbof_web_push_input?: (mask: number) => void;
  _openbof_web_step_ticks?: (ticks: number) => void;
  _openbof_web_sync_saves?: () => void;
  _openbof_web_status_json?: () => number;
  _openbof_web_shutdown?: () => void;
}

const buildDir = path.resolve(process.argv[2] || "build/wasm");
const headlessJs = fs.existsSync(path.join(buildDir, "bin", "host_headless.js"))
  ? path.join(buildDir, "bin", "host_headless.js")
  : path.join(buildDir, "bin", "openbof_headless.js");
const headlessWasm = headlessJs.replace(/\.js$/, ".wasm");
const webJs = fs.existsSync(path.join(buildDir, "web", "host_web.js"))
  ? path.join(buildDir, "web", "host_web.js")
  : path.join(buildDir, "web", "openbof_web.js");
const webWasm = webJs.replace(/\.js$/, ".wasm");

assert.ok(fs.existsSync(webJs), `missing ${webJs}`);

const packToml = Buffer.from(
  '[pack]\nid = "openbof.smoke_pack"\nversion = "1.0.0"\nrequires_sdk = "1.0.0"\ntype = "total_conversion"\n',
);
const dataLuau = Buffer.from("--!strict\nlocal _ = 1\n");
const require = createRequire(import.meta.url);

// 1. Run headless WASM under Node when present.
let headlessWasmBytes = 0;
if (fs.existsSync(headlessJs) && fs.existsSync(headlessWasm)) {
  const headlessOut: string[] = [];
  const headlessErr: string[] = [];
  const headlessExit = await new Promise<number>((resolve) => {
    const ctx: HeadlessVmContext = {
      console,
      process,
      Buffer,
      URL,
      TextDecoder,
      TextEncoder,
      setTimeout,
      clearTimeout,
      setInterval,
      clearInterval,
      WebAssembly,
      performance,
      crypto: globalThis.crypto,
      require,
      __dirname: path.dirname(headlessJs),
      __filename: headlessJs,
      Module: {
        wasmBinary: fs.readFileSync(headlessWasm),
        noInitialRun: true,
        print: (line) => headlessOut.push(String(line)),
        printErr: (line) => headlessErr.push(String(line)),
        preRun: [
          () => {
            assert.ok(ctx.FS, "Emscripten FS missing in preRun");
            ctx.FS.mkdir("/smoke_pack");
            ctx.FS.writeFile("/smoke_pack/pack.toml", packToml);
            ctx.FS.writeFile("/smoke_pack/data.luau", dataLuau);
          },
        ],
        onRuntimeInitialized() {
          assert.ok(ctx.callMain, "Emscripten callMain missing");
          const rc = ctx.callMain(["--pack", "/smoke_pack", "--ticks", "60", "--verify-formats"]);
          resolve(rc);
        },
      },
    };
    ctx.globalThis = ctx;
    ctx.global = ctx;
    vm.runInNewContext(fs.readFileSync(headlessJs, "utf8"), ctx, { filename: headlessJs });
  });
  const outText = headlessOut.join("\n");
  assert.equal(headlessExit, 0, `headless exited ${headlessExit}: ${headlessErr.join("\n")}`);
  assert.match(outText, /headless_telemetry/, `unexpected headless output: ${outText}`);
  assert.match(outText, /ticks=60/, `expected ticks=60 in headless output: ${outText}`);
  headlessWasmBytes = fs.statSync(headlessWasm).size;
}

// 2. Smoke-test modularized host_web.js + .wasm in Node.js.
const createWeb = require(webJs) as () => Promise<WebSmokeModule>;
const mod = await createWeb();
const isHostApi = typeof mod._host_web_init === "function";

const initFn = mod._host_web_init ?? mod._openbof_web_init;
assert.ok(initFn, "missing web init export");
assert.equal(initFn(1280, 720), 1, "web_init failed");

mod.FS.mkdir("/user");
mod.FS.mkdir("/user/smoke_pack");
mod.FS.writeFile("/user/smoke_pack/pack.toml", packToml);
mod.FS.writeFile("/user/smoke_pack/data.luau", dataLuau);

const mountFn = isHostApi ? "host_web_mount_pack_file" : "openbof_web_mount_pack_file";
const mounted = mod.ccall(mountFn, "number", ["string"], ["/user/smoke_pack"]);
assert.equal(mounted, 1, `${mountFn} failed`);

(mod._host_web_push_input ?? mod._openbof_web_push_input)?.(0x15);
(mod._host_web_step_ticks ?? mod._openbof_web_step_ticks)?.(120);
(mod._host_web_sync_saves ?? mod._openbof_web_sync_saves)?.();

const statusFn = mod._host_web_status_json ?? mod._openbof_web_status_json;
assert.ok(statusFn, "missing status_json export");
const status = JSON.parse(mod.UTF8ToString(statusFn())) as WebSmokeStatus;
assert.equal(status.backend, "webgl2", `unexpected backend: ${status.backend}`);
assert.equal(status.ticks, 120, `expected 120 ticks, got ${status.ticks}`);
assert.ok(status.packs_mounted >= 1, `expected packs_mounted >= 1, got ${status.packs_mounted}`);
assert.equal(status.snapshot_ok, true, "expected snapshot_ok === true");
assert.ok(status.rewind_frames > 0, `expected rewind_frames > 0, got ${status.rewind_frames}`);
assert.equal(status.input_mask, 0x15, `expected input_mask === 0x15, got ${status.input_mask}`);
assert.ok((status.entities ?? 0) > 0, `expected entities > 0, got ${status.entities}`);
assert.ok((status.actors ?? 0) > 0, `expected actors > 0, got ${status.actors}`);
assert.ok((status.vertices ?? 0) > 0, `expected projected vertices > 0, got ${status.vertices}`);
assert.ok((status.draw_calls ?? 0) > 0, `expected draw_calls > 0, got ${status.draw_calls}`);
assert.match(status.digest ?? "", /^[0-9a-f]{64}$/, `expected 64-hex SHA-256 digest, got ${status.digest}`);

(mod._host_web_shutdown ?? mod._openbof_web_shutdown)?.();

const wasmBytes = fs.statSync(webWasm).size;
console.log(
  `wasm-smoke PASS (${path.basename(buildDir)}): ticks=${status.ticks} phase=${status.phase} ` +
    `entities=${status.entities} verts=${status.vertices} draws=${status.draw_calls} ` +
    `packs=${status.packs_mounted} rewind=${status.rewind_frames} backend=${status.driver} ` +
    `digest=${(status.digest ?? "").slice(0, 12)} web_wasm=${wasmBytes}B headless_wasm=${headlessWasmBytes}B`,
);
