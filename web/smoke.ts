#!/usr/bin/env node
// Automated Node.js headless smoke test for OpenBOF WASM artifacts.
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
  packs_mounted: number;
  snapshot_ok: boolean;
  rewind_frames: number;
  input_mask: number;
}

interface OpenBOFWebSmokeModule {
  FS: {
    mkdir(path: string): void;
    writeFile(path: string, data: Uint8Array): void;
  };
  ccall(ident: string, returnType: string, argTypes: string[], args: unknown[]): number;
  UTF8ToString(ptr: number): string;
  _openbof_web_init(w: number, h: number): number;
  _openbof_web_push_input(mask: number): void;
  _openbof_web_step_ticks(ticks: number): void;
  _openbof_web_sync_saves(): void;
  _openbof_web_status_json(): number;
  _openbof_web_shutdown(): void;
}

const buildDir = path.resolve(process.argv[2] || "build/wasm");
const headlessJs = path.join(buildDir, "bin", "openbof_headless.js");
const headlessWasm = path.join(buildDir, "bin", "openbof_headless.wasm");
const webJs = path.join(buildDir, "web", "openbof_web.js");

assert.ok(fs.existsSync(headlessJs), `missing ${headlessJs}`);
assert.ok(fs.existsSync(webJs), `missing ${webJs}`);

const packToml = Buffer.from(
  '[pack]\nid = "openbof.smoke_pack"\nversion = "1.0.0"\nrequires_sdk = "1.0.0"\ntype = "total_conversion"\n',
);
const dataLuau = Buffer.from("--!strict\nlocal _ = 1\n");
const require = createRequire(import.meta.url);

// 1. Run openbof_headless.js under Node with MEMFS /smoke_pack populated via preRun.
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
assert.equal(headlessExit, 0, `openbof_headless exited ${headlessExit}: ${headlessErr.join("\n")}`);
assert.match(outText, /headless_telemetry/, `unexpected headless output: ${outText}`);
assert.match(outText, /ticks=60/, `expected ticks=60 in headless output: ${outText}`);

// 2. Smoke-test modularized openbof_web.js + .wasm in Node.js.
const createOpenBOF = require(webJs) as () => Promise<OpenBOFWebSmokeModule>;
const mod = await createOpenBOF();

assert.equal(mod._openbof_web_init(1280, 720), 1, "openbof_web_init failed");
mod.FS.mkdir("/user");
mod.FS.mkdir("/user/smoke_pack");
mod.FS.writeFile("/user/smoke_pack/pack.toml", packToml);
mod.FS.writeFile("/user/smoke_pack/data.luau", dataLuau);

const mounted = mod.ccall("openbof_web_mount_pack_file", "number", ["string"], ["/user/smoke_pack"]);
assert.equal(mounted, 1, "openbof_web_mount_pack_file failed");

mod._openbof_web_push_input(0x15);
mod._openbof_web_step_ticks(120);
mod._openbof_web_sync_saves();

const status = JSON.parse(mod.UTF8ToString(mod._openbof_web_status_json())) as WebSmokeStatus;
assert.equal(status.backend, "webgl2", `unexpected backend: ${status.backend}`);
assert.equal(status.ticks, 120, `expected 120 ticks, got ${status.ticks}`);
assert.ok(status.packs_mounted >= 1, `expected packs_mounted >= 1, got ${status.packs_mounted}`);
assert.equal(status.snapshot_ok, true, "expected snapshot_ok === true");
assert.ok(status.rewind_frames > 0, `expected rewind_frames > 0, got ${status.rewind_frames}`);
assert.equal(status.input_mask, 0x15, `expected input_mask === 0x15, got ${status.input_mask}`);

mod._openbof_web_shutdown();

const wasmBytes = fs.statSync(path.join(buildDir, "web", "openbof_web.wasm")).size;
const headlessWasmBytes = fs.statSync(path.join(buildDir, "bin", "openbof_headless.wasm")).size;
console.log(
  `wasm-smoke PASS (${path.basename(buildDir)}): ticks=${status.ticks} packs=${status.packs_mounted} ` +
    `rewind=${status.rewind_frames} backend=${status.driver} web_wasm=${wasmBytes}B headless_wasm=${headlessWasmBytes}B`,
);
