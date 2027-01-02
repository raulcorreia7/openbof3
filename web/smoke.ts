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
  game_module_loaded: boolean;
}

interface WebSmokeModule {
  FS: {
    mkdir(path: string): void;
    writeFile(path: string, data: Uint8Array): void;
  };
  ccall(ident: string, returnType: string, argTypes: string[], args: unknown[]): number;
  ccall(ident: string, returnType: "string", argTypes: string[], args: unknown[]): string;
  UTF8ToString(ptr: number): string;
  _host_web_init: (w: number, h: number) => number;
  _host_web_push_input: (mask: number) => void;
  _host_web_step_ticks: (ticks: number) => void;
  _host_web_reset?: () => void;
  _host_web_quick_save: (slot: number) => number;
  _host_web_quick_load: (slot: number) => number;
  _host_web_sync_saves: () => void;
  _host_web_status_json: () => number;
  _host_web_shutdown: () => void;
}

const buildDir = path.resolve(process.argv[2] || "build/wasm");
const headlessJs = path.join(buildDir, "bin", "host_headless.js");
const headlessWasm = headlessJs.replace(/\.js$/, ".wasm");
const webJs = path.join(buildDir, "web", "host_web.js");
const webWasm = webJs.replace(/\.js$/, ".wasm");

assert.ok(fs.existsSync(webJs), `missing ${webJs}`);
const webJsSource = fs.readFileSync(webJs, "utf8");
assert.equal(
  webJsSource.includes("JSEvents_requestFullscreen"),
  false,
  "host_web.js must not contain JSEvents_requestFullscreen hijack",
);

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
assert.equal(mod._host_web_init(1280, 720), 1, "host_web_init failed");

mod.FS.mkdir("/user");
mod.FS.mkdir("/user/smoke_pack");
mod.FS.writeFile("/user/smoke_pack/pack.toml", packToml);
mod.FS.writeFile("/user/smoke_pack/data.luau", dataLuau);

const mounted = mod.ccall("host_web_mount_pack_file", "number", ["string"], ["/user/smoke_pack"]);
assert.equal(mounted, 1, "host_web_mount_pack_file failed");

mod._host_web_push_input(0x15);
mod._host_web_step_ticks(120);
mod._host_web_sync_saves();

const readStatus = () => JSON.parse(mod.UTF8ToString(mod._host_web_status_json())) as WebSmokeStatus;
const status = readStatus();
assert.equal(status.backend, "webgl2", `unexpected backend: ${status.backend}`);
assert.equal(status.ticks, 120, `expected 120 ticks, got ${status.ticks}`);
assert.ok(status.packs_mounted >= 1, `expected packs_mounted >= 1, got ${status.packs_mounted}`);
assert.equal(status.snapshot_ok, true, "expected snapshot_ok === true");
assert.ok(status.rewind_frames > 0, `expected rewind_frames > 0, got ${status.rewind_frames}`);
assert.equal(status.input_mask, 0x15, `expected input_mask === 0x15, got ${status.input_mask}`);
assert.equal(status.game_module_loaded, true, `expected game_module_loaded === true, got ${status.game_module_loaded}`);
assert.ok((status.entities ?? 0) > 0, `expected entities > 0, got ${status.entities}`);
assert.ok((status.actors ?? 0) > 0, `expected actors > 0, got ${status.actors}`);
assert.ok((status.vertices ?? 0) > 0, `expected projected vertices > 0, got ${status.vertices}`);
assert.ok((status.draw_calls ?? 0) > 0, `expected draw_calls > 0, got ${status.draw_calls}`);
assert.match(status.digest ?? "", /^[0-9a-f]{64}$/, `expected 64-hex SHA-256 digest, got ${status.digest}`);

assert.equal(mod._host_web_quick_save(1), 1, "quick save did not commit before returning");
const enterMenu = () => {
  mod._host_web_push_input(0x40);
  mod._host_web_step_ticks(1);
  return readStatus();
};
const menu = enterMenu();
assert.equal(menu.ticks, status.ticks + 1);
assert.equal(menu.phase, "menu");
assert.equal(mod._host_web_quick_load(1), 1, "quick save was not immediately readable");
const loaded = readStatus();
assert.equal(loaded.ticks, status.ticks);
assert.equal(loaded.digest, status.digest);
assert.equal(enterMenu().digest, menu.digest, "restored input should reproduce the same menu transition");

assert.equal(typeof mod._host_web_reset, "function", "missing _host_web_reset export");
mod._host_web_reset();
const resetStatus = readStatus();
assert.equal(resetStatus.game_module_loaded, true, "game module unavailable after reset");
assert.equal(resetStatus.ticks, 0, `expected ticks === 0 after host_web_reset(), got ${resetStatus.ticks}`);

const preview = (steps: unknown[], preset = "hd2d", aspect = "16:9", flags = {}) =>
  JSON.parse(mod.ccall("host_web_dispatch_embed_message", "string", ["string"], [
    JSON.stringify({ type: "bof3:preview", requestId: "studio-test", steps, preset, aspect, ...flags }),
  ]));
const route = [{ input: 16, ticks: 6 }, { ticks: 12 }, { command: "status" }];
const first = preview(route);
assert.equal(first.ok, true);
assert.equal(first.requestId, "studio-test");
assert.equal(first.results[0].ok, true);
assert.equal(first.ticks, 18);
assert.equal(first.paused, true);
assert.equal(first.fallback, true);
assert.match(first.digest, /^[0-9a-f]{64}$/);
assert.equal(first.settingsApplied, true);
assert.equal(first.local_lighting, "unavailable");
assert.equal(first.local_lights_active, 0);
assert.equal(first.local_light_limit, 0);
assert.equal(first.local_shadow_maps, false);
assert.equal(first.ui_service, false);
assert.equal(first.ui_replaced_screens_mask, 0);
assert.equal(first.ui_meshes, 0);
const classic = preview(route, "vanilla", "4:3");
assert.equal(classic.settingsApplied, true);
assert.equal(classic.hd_lighting, false);
assert.deepEqual([classic.contentX, classic.contentY, classic.contentWidth, classic.contentHeight], [160, 0, 960, 720]);
const forced = preview(route, "vanilla", "16:9");
assert.equal(forced.aspectApplied, false);
assert.equal(forced.digest, classic.digest);
const enhanced = preview(route, "enhanced", "4:3");
assert.notEqual(enhanced.digest, classic.digest);
assert.equal(enhanced.hd_lighting, true);
const features = ["textureFilter", "sceneLighting", "localLights", "lightShadows", "geometryPrecision", "waterEffects"];
for (const key of features) {
  assert.equal(classic[key], false);
  assert.equal(enhanced[key], true);
}
const custom = preview(route, "enhanced", "4:3", { sceneLighting: false, localLights: false, geometryPrecision: false });
assert.equal(custom.hd_lighting, false);
assert.equal(custom.lightShadows, false);
assert.equal(custom.geometryPrecision, false);
assert.equal(custom.waterEffects, true);
assert.equal(preview(route, "enhanced", "4:3", { textureFilter: 1 }).ok, false);
const wide = preview(route, "enhanced", "21:9");
assert.deepEqual([wide.contentX, wide.contentY, wide.contentWidth, wide.contentHeight], [0, 86, 1280, 548]);
assert.notEqual(wide.digest, first.digest);
const unavailable = preview(route, "balanced", "21:9");
assert.equal(unavailable.preset, "enhanced");
assert.equal(unavailable.presetApplied, false);
assert.equal(unavailable.settingsApplied, false);
assert.equal(unavailable.digest, wide.digest);
assert.equal(preview(route, "unknown").ok, false);
assert.equal(preview(route, "enhanced", "0:0").ok, false);
assert.notEqual(preview([{ ticks: 18 }]).digest, first.digest);
assert.equal(preview([{ ticks: 7201 }]).ok, false);
assert.equal(preview([{ ticks: 1, input: -1 }]).ok, false);
assert.equal(preview([{ ticks: 1, command: "status" }]).ok, false);
assert.equal(preview(Array(65).fill({ command: "status" })).failedStep, 64);
assert.equal(preview([{ ticks: 4 }, { command: "unknown-studio-command" }]).failedStep, 1);
assert.deepEqual(preview(route), first);

mod._host_web_shutdown();

assert.equal(mod._host_web_init(390, 844), 1);
const portrait = preview(route, "enhanced", "auto");
assert.equal(portrait.settingsApplied, true);
assert.equal(portrait.aspect, "4:3");
assert.deepEqual([portrait.contentX, portrait.contentY, portrait.contentWidth, portrait.contentHeight], [0, 276, 390, 292]);
mod._host_web_shutdown();

const wasmBytes = fs.statSync(webWasm).size;
console.log(
  `wasm-smoke PASS (${path.basename(buildDir)}): ticks=${status.ticks} phase=${status.phase} ` +
    `entities=${status.entities} verts=${status.vertices} draws=${status.draw_calls} ` +
    `packs=${status.packs_mounted} rewind=${status.rewind_frames} backend=${status.driver} ` +
    `digest=${(status.digest ?? "").slice(0, 12)} web_wasm=${wasmBytes}B headless_wasm=${headlessWasmBytes}B`,
);
