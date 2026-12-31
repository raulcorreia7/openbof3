// Typed bindings over the Emscripten `createEngine` module exported by host_web.js.
import type { ArchiveVFS } from "./archive_extractor.ts";
import type { RendererKind, SaveVFS } from "./sources_loader.ts";
import { WEB_VERTEX_FLOATS, type ClearColor, type WebGpuFramePresenter } from "./webgpu_presenter.ts";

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
    await options.idbfsReady;
    return { idbfsReady: true };
  }
  if (!options.idbfsMounted || typeof options.fs?.syncfs !== "function") {
    return { idbfsReady: false };
  }
  await new Promise<void>((resolve) => {
    options.fs!.syncfs!(true, () => resolve());
  });
  return { idbfsReady: true };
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
  __idbfsReady?: Promise<unknown>;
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
  _host_web_frame_vertex_count?: () => number;
  _host_web_frame_clear_color_ptr?: () => number;
  _host_web_frame_batches_ptr?: () => number;
  _host_web_frame_batch_count?: () => number;
  _host_web_reset?: () => void;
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
  syncSaves(): void;
  statusJson(): string;
  renderToWebGpu(presenter: WebGpuFramePresenter): boolean;
  dispatchEmbed(json: string): string;
  execDevCommand(command: string): string;
  reset(): boolean;
  quickSave(slot: number): boolean;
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

function readVertices(heap: Float32Array, ptr: number, count: number): Float32Array {
  if (ptr <= 0 || count <= 0) return new Float32Array(0);
  const base = ptr >> 2;
  return heap.subarray(base, base + count * WEB_VERTEX_FLOATS);
}

function readBatches(raw: RawWebWasmModule): Uint32Array | undefined {
  const heap = raw.HEAPU32;
  const ptrFn = raw._host_web_frame_batches_ptr;
  const countFn = raw._host_web_frame_batch_count;
  if (!heap || !ptrFn || !countFn) return undefined;
  const count = countFn();
  const ptr = ptrFn();
  if (ptr <= 0 || count <= 0) return undefined;
  const base = ptr >> 2;
  return heap.subarray(base, base + count * 3);
}

function renderFrame(raw: RawWebWasmModule, presenter: WebGpuFramePresenter): boolean {
  const heap = raw.HEAPF32;
  const countFn = raw._host_web_frame_vertex_count;
  const ptrFn = raw._host_web_frame_vertices_ptr;
  const clearFn = raw._host_web_frame_clear_color_ptr;
  if (!heap || !countFn || !ptrFn || !clearFn) return false;
  const count = countFn();
  return presenter.render(
    readVertices(heap, ptrFn(), count),
    count,
    readClearColor(heap, clearFn()),
    readBatches(raw),
  );
}

function callString(raw: RawWebWasmModule, ident: string, arg: string, fallbackJson: string): string {
  try {
    return String(raw.ccall(ident, "string", ["string"], [arg]) ?? fallbackJson);
  } catch (err) {
    const message = err instanceof Error ? err.message : String(err);
    return JSON.stringify({ ok: false, error: `${ident} unavailable: ${message}` });
  }
}

function callSlot(fn: ((slot: number) => number) | undefined, slot: number): boolean {
  return fn ? fn(slot) === 1 : false;
}

export function bindWasmModule(raw: RawWebWasmModule): WebHostBindings {
  return {
    FS: raw.FS,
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
    syncSaves: () => raw._host_web_sync_saves(),
    statusJson: () => raw.UTF8ToString(raw._host_web_status_json()),
    renderToWebGpu: (presenter) => renderFrame(raw, presenter),
    dispatchEmbed: (json) => callString(raw, "host_web_dispatch_embed_message", json, "{}"),
    execDevCommand: (command) => callString(raw, "host_web_exec_dev_command", command, "{}"),
    reset(): boolean {
      raw._host_web_reset?.();
      return typeof raw._host_web_reset === "function";
    },
    quickSave: (slot) => callSlot(raw._host_web_quick_save, slot),
    quickLoad: (slot) => callSlot(raw._host_web_quick_load, slot),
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
