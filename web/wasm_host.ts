// Typed bindings over the Emscripten `createEngine` module exported by host_web.js.
import type { ArchiveVFS } from "./archive_extractor.ts";
import type { RendererKind, SaveVFS } from "./sources_loader.ts";
import {
  type ClearColor,
  WEB_DRAW_WORDS,
  WEB_LIGHT_FLOATS,
  WEB_LIT_FLOATS,
  WEB_SAMPLED_FLOATS,
  WEB_TEXTURE_WORDS,
  WEB_VERTEX_FLOATS,
  type WebGpuFramePresenter,
} from "./webgpu_presenter.ts";

export interface EmscriptenWebFS extends ArchiveVFS, SaveVFS {
  analyzePath(path: string): { exists: boolean };
  readFile(path: string): Uint8Array;
  syncfs?(populate: boolean, callback: (err: unknown) => void): void;
}

export interface RuntimeReadyOptions {
  runtimeInit: Promise<unknown>;
  fs?: { syncfs?: (populate: boolean, callback: (err: unknown) => void) => void } | null;
  idbfsMounted: boolean;
  idbfsReady?: Promise<unknown> | null;
}

export interface RuntimeReadyState {
  idbfsReady: boolean;
}

// Waits for Emscripten runtime initialization and async FS.syncfs(true) IDBFS hydration
// before allowing OPFS/IDB auto-launch, resume, or MEMFS writes.
export async function waitForRuntimeReady(options: RuntimeReadyOptions): Promise<RuntimeReadyState> {
  await options.runtimeInit;
  if (options.idbfsReady) {
    return { idbfsReady: (await options.idbfsReady) !== false };
  }
  if (!options.idbfsMounted || typeof options.fs?.syncfs !== "function") {
    return { idbfsReady: false };
  }
  return new Promise((resolve) => {
    options.fs!.syncfs!(true, (error) => resolve({ idbfsReady: !error }));
  });
}

export interface RuntimeReadyGate {
  readonly isReady: () => boolean;
  readonly isIdbfsReady: () => boolean;
  waitForReady(): Promise<RuntimeReadyState>;
  runWhenReady<T>(task: () => Promise<T> | T): Promise<T>;
}

export function createRuntimeReadyGate(options: RuntimeReadyOptions): RuntimeReadyGate {
  let ready = false;
  let idbfsReady = false;
  const readyPromise = waitForRuntimeReady(options).then((res) => {
    ready = true;
    idbfsReady = res.idbfsReady;
    return res;
  });
  return {
    isReady: () => ready,
    isIdbfsReady: () => idbfsReady,
    waitForReady: () => readyPromise,
    async runWhenReady<T>(task: () => Promise<T> | T): Promise<T> {
      await readyPromise;
      return task();
    },
  };
}

type CcallType = "number" | "string" | null;

interface RawWebWasmModule {
  FS: EmscriptenWebFS;
  __idbfsReady?: Promise<boolean>;
  __idbfsSaved?: Promise<boolean>;
  HEAPF32?: Float32Array;
  HEAPU32?: Uint32Array;
  UTF8ToString(ptr: number): string;
  ccall(ident: string, returnType: CcallType, argTypes: string[], args: unknown[]): unknown;
  _host_web_init(w: number, h: number): number;
  _host_web_status_json(): number;
  _host_web_push_input(mask: number): void;
  _host_web_step_ticks(ticks: number): void;
  _host_web_sync_saves(): void;
  _host_web_shutdown(): void;
  _host_web_frame_vertices_ptr?: () => number;
  _host_web_sampled_frame_ptr?: () => number;
  _host_web_frame_lighting_ptr?: () => number;
  _host_web_frame_scissor_ptr?: () => number;
  _host_web_frame_vertex_count?: () => number;
  _host_web_frame_clear_color_ptr?: () => number;
  _host_web_frame_batches_ptr?: () => number;
  _host_web_frame_batch_count?: () => number;
  _host_web_reset?: () => void;
  _host_web_embed_reply?: () => number;
  _host_web_mount_disc_image?: (size: number) => number;
  _host_web_quick_save?: (slot: number) => number;
  _host_web_quick_load?: (slot: number) => number;
  _host_web_set_muted?: (muted: number) => void;
  _host_web_set_paused?: (paused: number) => void;
  _host_web_set_output_sample_rate?: (hz: number) => void;
  _host_web_pcm_sample_rate?: () => number;
  _host_web_pcm_available_frames?: () => number;
  _host_web_pcm_buffer_ptr?: () => number;
  _host_web_pcm_drain?: (outPtr: number, maxFrames: number) => number;
}

type EngineFactory = (options: { canvas: HTMLCanvasElement | null }) => Promise<RawWebWasmModule>;

export interface WebHostBindings {
  readonly FS: EmscriptenWebFS;
  init(w: number, h: number): number;
  mountPackFile(path: string): boolean;
  setBackend(name: RendererKind, wgslReady: boolean): void;
  pushInput(mask: number): void;
  stepTicks(ticks: number): void;
  syncSaves(): Promise<boolean>;
  statusJson(): string;
  renderToWebGpu(presenter: WebGpuFramePresenter): boolean;
  dispatchEmbed(json: string): string;
  execDevCommand(command: string): string;
  exportSaveShare(scope: string, cardIndex: number, slot1Based: number, gameId: string): string;
  importSaveShare(shareString: string, cardIndex: number, slot1Based: number, gameId: string): string;
  encodeQrMatrix(payload: string): string;
  reset(): boolean;
  quickSave(slot: number): Promise<"saved" | "session" | "unavailable">;
  quickLoad(slot: number): boolean;
  setMuted(muted: boolean): boolean;
  setPaused(paused: boolean): boolean;
  setOutputSampleRate(hz: number): boolean;
  pcmSampleRate(): number;
  pcmAvailableFrames(): number;
  drainPcm(maxFrames?: number): Float32Array | null;
  shutdown(): void;
}

const DEFAULT_CLEAR: ClearColor = [0.06, 0.09, 0.13, 1.0];

function readClearColor(heap: Float32Array, ptr: number): ClearColor {
  if (ptr <= 0) return DEFAULT_CLEAR;
  const base = ptr >> 2;
  return [heap[base] ?? 0.06, heap[base + 1] ?? 0.09, heap[base + 2] ?? 0.13, heap[base + 3] ?? 1.0];
}

// Each export can grow WASM memory. Resolve all pointers before borrowing either heap view.
function renderColorFrame(
  raw: RawWebWasmModule,
  presenter: WebGpuFramePresenter,
  { count, drawCount, clear }: { count: number; drawCount: number; clear: number },
): boolean {
  const colors = raw._host_web_frame_vertices_ptr?.();
  const first = (raw._host_web_frame_batches_ptr?.() ?? 0) >>> 2;
  const floats = raw.HEAPF32;
  if (!floats || colors === undefined) return false;
  const base = colors >>> 2;
  return presenter.render(
    floats.subarray(base, base + count * WEB_VERTEX_FLOATS),
    count,
    readClearColor(floats, clear),
    first ? raw.HEAPU32?.subarray(first, first + drawCount * 3) : undefined,
  );
}

function readSceneVertices(words: Uint32Array, floats: Float32Array, frame: number, lit: number, count: number) {
  const start = words[lit || frame] >>> 2;
  const stride = lit ? WEB_LIT_FLOATS : WEB_SAMPLED_FLOATS;
  const end = start + count * stride;
  if ((!start && count) || end > floats.length) return undefined;
  const vertices = floats.subarray(start, end);
  if (!lit) return { vertices };
  const lights = words[lit + 1] >>> 2;
  if (!lights || lights + WEB_LIGHT_FLOATS > floats.length) return undefined;
  return { vertices, lighting: floats.subarray(lights, lights + WEB_LIGHT_FLOATS) };
}

function renderFrame(raw: RawWebWasmModule, presenter: WebGpuFramePresenter): boolean {
  const count = raw._host_web_frame_vertex_count?.();
  const drawCount = raw._host_web_frame_batch_count?.() ?? 0;
  const clear = raw._host_web_frame_clear_color_ptr?.();
  if (count === undefined || clear === undefined) return false;
  const frame = (raw._host_web_sampled_frame_ptr?.() ?? 0) >>> 2;
  if (!frame) return renderColorFrame(raw, presenter, { count, drawCount, clear });
  const clip = (raw._host_web_frame_scissor_ptr?.() ?? 0) >>> 2;
  const lit = (raw._host_web_frame_lighting_ptr?.() ?? 0) >>> 2;
  const floats = raw.HEAPF32;
  const words = raw.HEAPU32;
  if (!floats || !words || Math.max(frame + 4, clip + 4, lit + 2) > words.length) return false;
  const scene = readSceneVertices(words, floats, frame, lit, count);
  if (!scene) return false;
  const draws = words[frame + 1] >>> 2;
  const textures = words[frame + 2] >>> 2;
  const textureWords = words[frame + 3] * WEB_TEXTURE_WORDS;
  if (draws + drawCount * WEB_DRAW_WORDS > words.length || textures + textureWords > words.length) return false;
  return presenter.render(
    scene.vertices,
    count,
    readClearColor(floats, clear),
    {
      draws: words.subarray(draws, draws + drawCount * WEB_DRAW_WORDS),
      textures: words.subarray(textures, textures + textureWords),
      heap: new Uint8Array(words.buffer),
      scissor: clip ? words.subarray(clip, clip + 4) : undefined,
      lighting: scene.lighting,
    },
  );
}

function callWasmString(
  raw: RawWebWasmModule,
  ident: string,
  argTypes: string[],
  args: unknown[],
  fallbackJson: string,
): string {
  try {
    return String(raw.ccall(ident, "string", argTypes, args) ?? fallbackJson);
  } catch (err) {
    const message = err instanceof Error ? err.message : String(err);
    return JSON.stringify({ ok: false, error: `${ident} unavailable: ${message}` });
  }
}

function callString(raw: RawWebWasmModule, ident: string, arg: string, fallbackJson: string): string {
  return callWasmString(raw, ident, ["string"], [arg], fallbackJson);
}

function bindSaveSlots(raw: RawWebWasmModule): Pick<WebHostBindings, "syncSaves" | "quickSave" | "quickLoad"> {
  return {
    async syncSaves() {
      raw._host_web_sync_saves();
      return (await raw.__idbfsSaved) === true;
    },
    async quickSave(slot) {
      if (raw._host_web_quick_save?.(slot) !== 1) return "unavailable";
      return (await raw.__idbfsSaved) ? "saved" : "session";
    },
    quickLoad: (slot) => raw._host_web_quick_load?.(slot) === 1,
  };
}

function bindSaveShare(
  raw: RawWebWasmModule,
): Pick<WebHostBindings, "exportSaveShare" | "importSaveShare" | "encodeQrMatrix"> {
  const sig = ["string", "number", "number", "string"];
  return {
    exportSaveShare: (scope, cardIndex, slot1Based, gameId) =>
      callWasmString(raw, "host_web_save_export", sig, [scope, cardIndex, slot1Based, gameId], "{}"),
    importSaveShare: (shareString, cardIndex, slot1Based, gameId) =>
      callWasmString(raw, "host_web_save_import", sig, [shareString, cardIndex, slot1Based, gameId], "{}"),
    encodeQrMatrix: (payload) => callString(raw, "host_web_qr_encode", payload, "{}"),
  };
}

export function bindWasmModule(raw: RawWebWasmModule): WebHostBindings {
  return {
    FS: raw.FS,
    ...bindSaveSlots(raw),
    ...bindSaveShare(raw),
    init: (w, h) => raw._host_web_init(w, h),
    mountPackFile: (path) => raw.ccall("host_web_mount_pack_file", "number", ["string"], [path]) === 1,
    setBackend(name, wgslReady): void {
      try {
        raw.ccall("host_web_set_backend", "number", ["string", "number"], [name, wgslReady ? 1 : 0]);
      } catch {
        // Older artifact without host_web_set_backend; keep running cleanly.
      }
    },
    pushInput: (mask) => raw._host_web_push_input(mask),
    stepTicks: (ticks) => raw._host_web_step_ticks(ticks),
    statusJson: () => raw.UTF8ToString(raw._host_web_status_json()),
    renderToWebGpu: (presenter) => renderFrame(raw, presenter),
    dispatchEmbed(json) {
      const reply = callString(raw, "host_web_dispatch_embed_message", json, "");
      if (reply) return reply;
      // Retrieve the completed reply without executing a fiber-backed preview twice.
      const ptr = raw._host_web_embed_reply?.();
      return ptr ? raw.UTF8ToString(ptr) : "";
    },
    execDevCommand: (command) => callString(raw, "host_web_exec_dev_command", command, "{}"),
    reset(): boolean {
      raw._host_web_reset?.();
      return typeof raw._host_web_reset === "function";
    },
    setMuted(muted): boolean {
      raw._host_web_set_muted?.(muted ? 1 : 0);
      return typeof raw._host_web_set_muted === "function";
    },
    setPaused(paused): boolean {
      raw._host_web_set_paused?.(paused ? 1 : 0);
      return typeof raw._host_web_set_paused === "function";
    },
    setOutputSampleRate(hz): boolean {
      const clamped = Math.max(8000, Math.floor(hz));
      raw._host_web_set_output_sample_rate?.(clamped);
      return typeof raw._host_web_set_output_sample_rate === "function";
    },
    pcmSampleRate(): number {
      return raw._host_web_pcm_sample_rate ? raw._host_web_pcm_sample_rate() : 48000;
    },
    pcmAvailableFrames(): number {
      return raw._host_web_pcm_available_frames ? raw._host_web_pcm_available_frames() : 0;
    },
    drainPcm(maxFrames = 4096): Float32Array | null {
      const drained = maxFrames > 0 ? (raw._host_web_pcm_drain?.(0, maxFrames) ?? 0) : 0;
      const ptr = drained > 0 ? (raw._host_web_pcm_buffer_ptr?.() ?? 0) : 0;
      return ptr > 0 && raw.HEAPF32 ? raw.HEAPF32.slice(ptr >> 2, (ptr >> 2) + drained * 2) : null;
    },
    shutdown: () => raw._host_web_shutdown(),
  };
}

export function resolveEngineFactory(win: Window): EngineFactory {
  const factory = (win as Window & { createEngine?: EngineFactory }).createEngine;
  if (typeof factory !== "function") {
    throw new Error("Missing WASM factory export createEngine (host_web.js not loaded)");
  }
  return factory;
}
