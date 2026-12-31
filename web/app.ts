import {
  collectEntriesFromDataTransfer,
  collectEntriesFromFiles,
  detectArchiveFormat,
  extractAndMountDisc,
  fetchDiscSourceFromUrl,
  resolveDiscMount,
  sanitizeArchivePath,
  stageEntriesToVFS,
  type ArchiveEntry,
  type ArchiveVFS,
  type MountedDiscResult,
  type PickedFileLike,
} from "./archive_extractor.ts";
import {
  assertSafeUrl,
  exportSaveFiles,
  fetchWithProgressAndCache,
  importSaveFile,
  parseAndValidateSourcesToml,
  parseSourceQueryParams,
  type RendererKind,
  type SaveVFS,
  type SourcesConfig,
} from "./sources_loader.ts";

export interface WebCameraTelemetry {
  x: number;
  y: number;
  z: number;
  yaw: number;
  pitch: number;
  distance: number;
  active: boolean;
}

export interface WebRuntimeStatus {
  backend?: string;
  driver?: string;
  webgpu_supported?: boolean;
  webgpu_active?: boolean;
  wgsl_ready?: boolean;
  webgl_active?: boolean;
  ticks: number;
  entities?: number;
  actors?: number;
  phase?: string;
  camera?: WebCameraTelemetry;
  draw_calls?: number;
  meshes?: number;
  sprites?: number;
  quads?: number;
  ui_elements?: number;
  vertices?: number;
  digest?: string;
  packs_mounted: number;
  rewind_frames: number;
  idbfs_mounted?: boolean;
  input_mask?: number;
  game_module_loaded?: boolean;
  last_error?: string;
}

export interface WebGpuCompilationMessageLike {
  type: "error" | "warning" | "info" | string;
  message: string;
}

export interface WebGpuShaderModuleLike {
  getCompilationInfo?: () => Promise<{ messages: readonly WebGpuCompilationMessageLike[] }>;
}

export interface WebGpuBufferLike {
  size: number;
  destroy(): void;
}

export interface WebGpuRenderPassEncoderLike {
  setPipeline(pipeline: unknown): void;
  setVertexBuffer(slot: number, buffer: WebGpuBufferLike): void;
  draw(vertexCount: number, instanceCount?: number, firstVertex?: number, firstInstance?: number): void;
  end(): void;
}

export interface WebGpuCommandEncoderLike {
  beginRenderPass(desc: {
    colorAttachments: Array<{
      view: unknown;
      loadOp: "clear" | "load";
      storeOp: "store" | "discard";
      clearValue: { r: number; g: number; b: number; a: number };
    }>;
  }): WebGpuRenderPassEncoderLike;
  finish(): unknown;
}

export interface WebGpuQueueLike {
  writeBuffer(buffer: WebGpuBufferLike, bufferOffset: number, data: ArrayBufferView | ArrayBufferLike, dataOffset?: number, size?: number): void;
  submit(commandBuffers: readonly unknown[]): void;
}

export interface WebGpuDeviceLike {
  queue: WebGpuQueueLike;
  createShaderModule(desc: { code: string; label?: string }): WebGpuShaderModuleLike;
  createRenderPipeline(desc: unknown): unknown;
  createBuffer(desc: { size: number; usage: number; label?: string }): WebGpuBufferLike;
  createCommandEncoder(desc?: { label?: string }): WebGpuCommandEncoderLike;
}

export interface WebGpuAdapterLike {
  requestDevice(): Promise<WebGpuDeviceLike | null>;
}

export interface WebGpuContextLike {
  configure(config: { device: WebGpuDeviceLike; format: string; alphaMode: "opaque" | "premultiplied" }): void;
  getCurrentTexture(): { createView(): unknown };
}

export interface WebGpuInterfaceLike {
  requestAdapter(options?: { powerPreference?: "high-performance" | "low-power" }): Promise<WebGpuAdapterLike | null>;
  getPreferredCanvasFormat(): string;
}

export interface WebGpuCanvasLike {
  getContext(contextId: "webgpu"): WebGpuContextLike | null;
}

export interface WebGpuFramePresenter {
  readonly format: string;
  readonly wgslSource: string;
  render(vertices: Float32Array, vertexCount: number, clearColor: readonly [number, number, number, number]): boolean;
  destroy(): void;
}

export interface WebGraphicsBackendSelection {
  backend: RendererKind;
  wgslReady: boolean;
  presenter: WebGpuFramePresenter | null;
  reason: string;
}

// Matches hosts/web/main.cpp WebVertex (pos: vec3<f32> @ 0, color: vec4<f32> @ 12, stride 28 bytes).
export const WEB_VERTEX_FLOATS = 7;
export const WEB_VERTEX_STRIDE_BYTES = 28;
const GPUBUFFER_USAGE_VERTEX = 0x0020;
const GPUBUFFER_USAGE_COPY_DST = 0x0008;

export const DEFAULT_WEBGPU_SCENE_WGSL = `
struct VertexIn {
  @location(0) pos: vec3<f32>,
  @location(1) color: vec4<f32>,
};

struct VertexOut {
  @builtin(position) clip_pos: vec4<f32>,
  @location(0) color: vec4<f32>,
};

@vertex
fn vs_main(input: VertexIn) -> VertexOut {
  var out: VertexOut;
  out.clip_pos = vec4<f32>(input.pos, 1.0);
  out.color = input.color;
  return out;
}

@fragment
fn fs_main(input: VertexOut) -> @location(0) vec4<f32> {
  return input.color;
}
`;

export async function probeWebGpuBackend(options: {
  preferredRenderer?: RendererKind | "auto";
  gpu?: WebGpuInterfaceLike | null;
  canvas?: WebGpuCanvasLike | null;
  wgslSource?: string;
}): Promise<WebGraphicsBackendSelection> {
  const preferred = options.preferredRenderer ?? "auto";
  if (preferred === "webgl2") {
    return { backend: "webgl2", wgslReady: false, presenter: null, reason: "requested-webgl2" };
  }
  if (preferred === "null") {
    return { backend: "null", wgslReady: false, presenter: null, reason: "requested-null" };
  }
  const gpu = options.gpu ?? null;
  const canvas = options.canvas ?? null;
  if (!gpu || !canvas) {
    return { backend: "webgl2", wgslReady: false, presenter: null, reason: "webgpu-unavailable" };
  }

  try {
    const adapter = await gpu.requestAdapter({ powerPreference: "high-performance" });
    if (!adapter) {
      return { backend: "webgl2", wgslReady: false, presenter: null, reason: "no-webgpu-adapter" };
    }
    const device = await adapter.requestDevice();
    if (!device) {
      return { backend: "webgl2", wgslReady: false, presenter: null, reason: "no-webgpu-device" };
    }
    const context = canvas.getContext("webgpu");
    if (!context) {
      return { backend: "webgl2", wgslReady: false, presenter: null, reason: "no-webgpu-context" };
    }

    const format = gpu.getPreferredCanvasFormat();
    context.configure({ device, format, alphaMode: "opaque" });

    const wgslSource = options.wgslSource ?? DEFAULT_WEBGPU_SCENE_WGSL;
    const shaderModule = device.createShaderModule({ code: wgslSource, label: "engine_web_scene_wgsl" });
    if (shaderModule.getCompilationInfo) {
      const info = await shaderModule.getCompilationInfo();
      const firstErr = info.messages.find((m) => m.type === "error");
      if (firstErr) {
        return {
          backend: "webgl2",
          wgslReady: false,
          presenter: null,
          reason: `wgsl-compile-error:${firstErr.message}`,
        };
      }
    }

    const pipeline = device.createRenderPipeline({
      label: "engine_web_scene_pipeline",
      layout: "auto",
      vertex: {
        module: shaderModule,
        entryPoint: "vs_main",
        buffers: [
          {
            arrayStride: WEB_VERTEX_STRIDE_BYTES,
            attributes: [
              { shaderLocation: 0, offset: 0, format: "float32x3" },
              { shaderLocation: 1, offset: 12, format: "float32x4" },
            ],
          },
        ],
      },
      fragment: {
        module: shaderModule,
        entryPoint: "fs_main",
        targets: [
          {
            format,
            blend: {
              color: { srcFactor: "src-alpha", dstFactor: "one-minus-src-alpha", operation: "add" },
              alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
            },
          },
        ],
      },
      primitive: { topology: "triangle-list", cullMode: "none" },
    });

    let vertexBuffer: WebGpuBufferLike | null = null;
    let vertexBufferBytes = 0;

    const presenter: WebGpuFramePresenter = {
      format,
      wgslSource,
      render(vertices: Float32Array, vertexCount: number, clearColor: readonly [number, number, number, number]): boolean {
        const byteLength = vertexCount * WEB_VERTEX_STRIDE_BYTES;
        if (byteLength > 0) {
          if (!vertexBuffer || byteLength > vertexBufferBytes) {
            vertexBuffer?.destroy();
            const alignedBytes = Math.max(4096, Math.ceil(byteLength / 256) * 256);
            vertexBuffer = device.createBuffer({
              size: alignedBytes,
              usage: GPUBUFFER_USAGE_VERTEX | GPUBUFFER_USAGE_COPY_DST,
              label: "engine_web_frame_vb",
            });
            vertexBufferBytes = alignedBytes;
          }
          const copyBytes = Math.min(byteLength, vertices.byteLength);
          const byteView = new Uint8Array(vertices.buffer, vertices.byteOffset, copyBytes);
          device.queue.writeBuffer(vertexBuffer, 0, byteView, 0, copyBytes);
        }
        const encoder = device.createCommandEncoder({ label: "engine_web_frame" });
        const pass = encoder.beginRenderPass({
          colorAttachments: [
            {
              view: context.getCurrentTexture().createView(),
              loadOp: "clear",
              storeOp: "store",
              clearValue: { r: clearColor[0], g: clearColor[1], b: clearColor[2], a: clearColor[3] },
            },
          ],
        });
        if (vertexBuffer && vertexCount > 0) {
          pass.setPipeline(pipeline);
          pass.setVertexBuffer(0, vertexBuffer);
          pass.draw(vertexCount, 1, 0, 0);
        }
        pass.end();
        device.queue.submit([encoder.finish()]);
        return true;
      },
      destroy(): void {
        vertexBuffer?.destroy();
        vertexBuffer = null;
        vertexBufferBytes = 0;
      },
    };

    return { backend: "webgpu", wgslReady: true, presenter, reason: "webgpu-wgsl" };
  } catch (err) {
    const msg = err instanceof Error ? err.message : String(err);
    return { backend: "webgl2", wgslReady: false, presenter: null, reason: `webgpu-fallback:${msg}` };
  }
}

interface EmscriptenWebFS extends ArchiveVFS, SaveVFS {
  analyzePath(path: string): { exists: boolean };
  readFile(path: string): Uint8Array;
}

interface RawWebWasmModule {
  FS: EmscriptenWebFS;
  HEAPF32?: Float32Array;
  UTF8ToString(ptr: number): string;
  ccall(ident: string, returnType: string, argTypes: string[], args: unknown[]): number;
  _host_web_init?: (w: number, h: number) => number;
  _host_web_status_json?: () => number;
  _host_web_push_input?: (mask: number) => void;
  _host_web_step_ticks?: (ticks: number) => void;
  _host_web_sync_saves?: () => void;
  _host_web_shutdown?: () => void;
  _host_web_frame_vertices_ptr?: () => number;
  _host_web_frame_vertex_count?: () => number;
  _host_web_frame_clear_color_ptr?: () => number;
  _openbof_web_init?: (w: number, h: number) => number;
  _openbof_web_status_json?: () => number;
  _openbof_web_push_input?: (mask: number) => void;
  _openbof_web_step_ticks?: (ticks: number) => void;
  _openbof_web_sync_saves?: () => void;
  _openbof_web_shutdown?: () => void;
}

interface WebHostBindings {
  raw: RawWebWasmModule;
  FS: EmscriptenWebFS;
  init(w: number, h: number): number;
  mountPackFile(path: string): number;
  setBackend(name: RendererKind, wgslReady: boolean): void;
  pushInput(mask: number): void;
  stepTicks(ticks: number): void;
  syncSaves(): void;
  status(): WebRuntimeStatus;
  renderToWebGpu(presenter: WebGpuFramePresenter): boolean;
  shutdown(): void;
}

interface DirectoryEntryHandleLike {
  kind: "file" | "directory";
  getFile?: () => Promise<PickedFileLike>;
  entries?: () => AsyncIterable<[string, DirectoryEntryHandleLike]>;
}

interface WindowWithPickers extends Window {
  showDirectoryPicker?: (options?: { mode?: "read" | "readwrite" }) => Promise<DirectoryEntryHandleLike>;
  createEngine?: (options?: { canvas?: HTMLCanvasElement | null }) => Promise<RawWebWasmModule>;
  createOpenBOF?: (options?: { canvas?: HTMLCanvasElement | null }) => Promise<RawWebWasmModule>;
}

function bindWasmModule(raw: RawWebWasmModule): WebHostBindings {
  const isHostApi = typeof raw._host_web_init === "function";
  const mountFn = isHostApi ? "host_web_mount_pack_file" : "openbof_web_mount_pack_file";
  return {
    raw,
    FS: raw.FS,
    init(w: number, h: number): number {
      const fn = raw._host_web_init ?? raw._openbof_web_init;
      if (!fn) throw new Error("WASM module missing web init export");
      return fn(w, h);
    },
    mountPackFile(path: string): number {
      return raw.ccall(mountFn, "number", ["string"], [path]);
    },
    setBackend(name: RendererKind, wgslReady: boolean): void {
      if (!isHostApi) return;
      try {
        raw.ccall("host_web_set_backend", "number", ["string", "number"], [name, wgslReady ? 1 : 0]);
      } catch {
        // Older WASM artifact without host_web_set_backend; keep running cleanly.
      }
    },
    pushInput(mask: number): void {
      (raw._host_web_push_input ?? raw._openbof_web_push_input)?.(mask);
    },
    stepTicks(ticks: number): void {
      (raw._host_web_step_ticks ?? raw._openbof_web_step_ticks)?.(ticks);
    },
    syncSaves(): void {
      (raw._host_web_sync_saves ?? raw._openbof_web_sync_saves)?.();
    },
    status(): WebRuntimeStatus {
      const fn = raw._host_web_status_json ?? raw._openbof_web_status_json;
      if (!fn) throw new Error("WASM module missing status_json export");
      return JSON.parse(raw.UTF8ToString(fn())) as WebRuntimeStatus;
    },
    renderToWebGpu(presenter: WebGpuFramePresenter): boolean {
      const heap = raw.HEAPF32;
      const countFn = raw._host_web_frame_vertex_count;
      const ptrFn = raw._host_web_frame_vertices_ptr;
      const clearFn = raw._host_web_frame_clear_color_ptr;
      if (!heap || !countFn || !ptrFn || !clearFn) return false;
      const count = countFn();
      const vPtr = ptrFn();
      const cPtr = clearFn();
      const clear: [number, number, number, number] =
        cPtr > 0
          ? [heap[cPtr >> 2] ?? 0.06, heap[(cPtr >> 2) + 1] ?? 0.09, heap[(cPtr >> 2) + 2] ?? 0.13, heap[(cPtr >> 2) + 3] ?? 1.0]
          : [0.06, 0.09, 0.13, 1.0];
      const verts =
        vPtr > 0 && count > 0
          ? heap.subarray(vPtr >> 2, (vPtr >> 2) + count * WEB_VERTEX_FLOATS)
          : new Float32Array(0);
      return presenter.render(verts, count, clear);
    },
    shutdown(): void {
      (raw._host_web_shutdown ?? raw._openbof_web_shutdown)?.();
    },
  };
}

const KEY_BITS = new Map<string, number>([
  ["ArrowUp", 1 << 0],
  ["KeyW", 1 << 0],
  ["ArrowDown", 1 << 1],
  ["KeyS", 1 << 1],
  ["ArrowLeft", 1 << 2],
  ["KeyA", 1 << 2],
  ["ArrowRight", 1 << 3],
  ["KeyD", 1 << 3],
  ["Enter", 1 << 4],
  ["KeyZ", 1 << 4],
  ["Escape", 1 << 5],
  ["KeyX", 1 << 5],
  ["KeyM", 1 << 6],
]);

let Host: WebHostBindings | null = null;
let ActiveBackend: WebGraphicsBackendSelection = {
  backend: "webgl2",
  wgslReady: false,
  presenter: null,
  reason: "uninitialized",
};
let running = false;
let rafId = 0;
let heldKeys = 0;
let activeConfig: SourcesConfig | null = null;

function requireEl<T extends HTMLElement = HTMLElement>(id: string): T {
  const node = document.getElementById(id);
  if (!node) throw new Error(`Missing DOM element #${id}`);
  return node as T;
}

function optionalEl(id: string): HTMLElement | null {
  return document.getElementById(id);
}

function errorMessage(err: unknown): string {
  return err instanceof Error ? err.message : String(err);
}

const logLine = (msg: string): void => {
  const pre = requireEl<HTMLPreElement>("log");
  pre.textContent = `${pre.textContent ?? ""}${msg}\n`.slice(-4000);
  pre.scrollTop = pre.scrollHeight;
};

function setProgress(label: string, loaded: number, total: number): void {
  const wrap = requireEl<HTMLDivElement>("progress-wrap");
  const bar = requireEl<HTMLProgressElement>("progress-bar");
  const text = requireEl<HTMLSpanElement>("progress-label");
  wrap.hidden = false;
  if (total > 0) {
    const pct = Math.min(100, Math.round((loaded / total) * 100));
    bar.value = pct;
    text.textContent = `${label}: ${pct}% (${loaded}/${total} bytes)`;
  } else {
    bar.removeAttribute("value");
    text.textContent = `${label}: ${loaded} bytes`;
  }
}

function readStatus(): WebRuntimeStatus | null {
  return Host ? Host.status() : null;
}

function updateHud(): void {
  const st = readStatus();
  if (!st) return;
  const backendLabel =
    st.webgpu_active || ActiveBackend.backend === "webgpu"
      ? st.wgsl_ready || ActiveBackend.wgslReady
        ? "WebGPU (WGSL)"
        : "WebGPU"
      : st.webgl_active
        ? "WebGL2"
        : st.driver || st.backend || "-";
  requireEl("stat-backend").textContent = backendLabel;
  requireEl("stat-ticks").textContent = String(st.ticks);
  requireEl("stat-packs").textContent = String(st.packs_mounted);
  requireEl("stat-rewind").textContent = String(st.rewind_frames);
  requireEl("stat-storage").textContent = st.idbfs_mounted ? "IDBFS" : "MEMFS";
  requireEl("stat-input").textContent = `0x${(st.input_mask || 0).toString(16)}`;
  const phaseEl = optionalEl("stat-phase");
  if (phaseEl) phaseEl.textContent = st.phase || "-";
  const entEl = optionalEl("stat-entities");
  if (entEl) entEl.textContent = `${st.entities ?? 0} (${st.actors ?? 0} actors)`;
  const drawEl = optionalEl("stat-draws");
  if (drawEl) drawEl.textContent = `${st.draw_calls ?? 0} (${st.vertices ?? 0}v)`;
  const digestEl = optionalEl("stat-digest");
  if (digestEl) digestEl.textContent = st.digest ? st.digest.slice(0, 12) : "-";
  if (activeConfig) {
    requireEl("stat-locale").textContent = activeConfig.runtime.locale;
    const flags: string[] = [];
    if (activeConfig.runtime.vanilla) flags.push("vanilla");
    if (activeConfig.runtime.dev_mode) flags.push("dev");
    flags.push(`${activeConfig.runtime.threads}t`);
    requireEl("stat-mode").textContent = flags.join(" / ");
  }
}

function pollGamepadMask(): number {
  const pads = navigator.getGamepads ? navigator.getGamepads() : [];
  let mask = 0;
  for (const pad of pads) {
    if (!pad) continue;
    if (pad.buttons[12]?.pressed || (pad.axes[1] ?? 0) < -0.5) mask |= 1 << 0;
    if (pad.buttons[13]?.pressed || (pad.axes[1] ?? 0) > 0.5) mask |= 1 << 1;
    if (pad.buttons[14]?.pressed || (pad.axes[0] ?? 0) < -0.5) mask |= 1 << 2;
    if (pad.buttons[15]?.pressed || (pad.axes[0] ?? 0) > 0.5) mask |= 1 << 3;
    if (pad.buttons[0]?.pressed) mask |= 1 << 4;
    if (pad.buttons[1]?.pressed) mask |= 1 << 5;
  }
  return mask;
}

function presentActiveFrame(): void {
  if (Host && ActiveBackend.presenter) {
    Host.renderToWebGpu(ActiveBackend.presenter);
  }
}

function loopFrame(): void {
  if (!running || !Host) return;
  const mask = heldKeys | pollGamepadMask();
  Host.pushInput(mask);
  Host.stepTicks(1);
  presentActiveFrame();
  updateHud();
  rafId = requestAnimationFrame(loopFrame);
}

function ensureUserDir(host: WebHostBindings): void {
  if (!host.FS.analyzePath("/user").exists) {
    host.FS.mkdir("/user");
  }
}

function writeAndMountBytes(name: string, bytes: Uint8Array): boolean {
  if (!Host) return false;
  ensureUserDir(Host);
  const safeName = name.replace(/[^a-zA-Z0-9._-]/g, "_");
  const target = `/user/${safeName}`;
  Host.FS.writeFile(target, bytes);
  const ok = Host.mountPackFile(target);
  logLine(ok ? `Mounted ${safeName} (${bytes.byteLength} bytes)` : `Failed to mount ${safeName}`);
  updateHud();
  return ok === 1;
}

function startLoop(): void {
  if (running || !Host) return;
  running = true;
  requireEl("btn-run").textContent = "Pause";
  requireEl<HTMLCanvasElement>("canvas").focus();
  rafId = requestAnimationFrame(loopFrame);
}

function mountResolvedDisc(mount: MountedDiscResult): void {
  if (!Host) return;
  const target = mount.bfsPath || mount.folderPath || mount.cuePath;
  const cacheNote = mount.fromExtractedCache ? ", extracted cache hit" : "";
  const ok = target ? Host.mountPackFile(target) : 0;
  const detail = mount.kind === "folder" ? `${mount.fileCount} file(s)` : `${mount.tracks.length} track(s)`;
  logLine(
    ok === 1
      ? `Mounted ${mount.kind || mount.format} ${target} (${detail}, ${mount.totalBytes} bytes${cacheNote})`
      : `Failed to mount ${mount.kind || mount.format} ${target}`,
  );
  updateHud();
  if (ok === 1) {
    startLoop();
  }
}

async function mountUserEntries(entries: ArchiveEntry[]): Promise<void> {
  if (!Host || !entries.length) return;
  const discEntries: ArchiveEntry[] = [];
  for (const entry of entries) {
    const lower = entry.path.toLowerCase();
    if (lower.endsWith(".pk4")) {
      writeAndMountBytes(entry.path, entry.data);
      continue;
    }
    if (lower.endsWith("sources.toml")) {
      try {
        await applySourcesToml(new TextDecoder().decode(entry.data));
      } catch (err) {
        logLine(`Invalid ${entry.path}: ${errorMessage(err)}`);
      }
      continue;
    }
    const fmt = detectArchiveFormat(entry.path, entry.data, "auto");
    if (fmt === "7z" || fmt === "zip") {
      try {
        const mount = await extractAndMountDisc({
          bytes: entry.data,
          name: entry.path,
          format: fmt,
          entryCue: activeConfig?.disc?.entry_cue ?? "",
          extractorWasmUrl: activeConfig?.disc?.extractor_wasm_url ?? "",
          cacheMode: activeConfig?.disc?.cache ?? "indexeddb",
          fs: Host.FS,
          mountRoot: "/disc",
          onProgress: (loaded, total) => setProgress(`extract:${entry.path}`, loaded, total),
        });
        mountResolvedDisc(mount);
      } catch (err) {
        logLine(`Archive mount failed (${entry.path}): ${errorMessage(err)}`);
      }
      requireEl("progress-wrap").hidden = true;
      continue;
    }
    discEntries.push(entry);
  }
  if (discEntries.length > 0) {
    try {
      const { stagedFiles } = stageEntriesToVFS(Host.FS, discEntries, "/disc");
      const mount = resolveDiscMount(Host.FS, stagedFiles, {
        mountRoot: "/disc",
        entryCue: activeConfig?.disc?.entry_cue ?? "",
      });
      mountResolvedDisc({ ...mount, format: "local", fromExtractedCache: false });
    } catch (err) {
      logLine(`Disc staging failed: ${errorMessage(err)}`);
    }
  }
}

async function collectEntriesFromDirectoryHandle(
  dirHandle: DirectoryEntryHandleLike,
  prefix = "",
): Promise<ArchiveEntry[]> {
  const entries: ArchiveEntry[] = [];
  if (!dirHandle.entries) return entries;
  for await (const [name, handle] of dirHandle.entries()) {
    const rel = prefix ? `${prefix}/${name}` : name;
    if (handle.kind === "directory") {
      entries.push(...(await collectEntriesFromDirectoryHandle(handle, rel)));
    } else if (handle.kind === "file" && handle.getFile) {
      const file = await handle.getFile();
      entries.push({ path: sanitizeArchivePath(rel), data: new Uint8Array(await file.arrayBuffer()) });
    }
  }
  return entries;
}

async function mountUserFiles(fileList: FileList | null): Promise<void> {
  try {
    const entries = await collectEntriesFromFiles(fileList);
    await mountUserEntries(entries);
  } catch (err) {
    logLine(`File load failed: ${errorMessage(err)}`);
  }
}

async function pickDiscFolder(ev: Event): Promise<void> {
  const win = window as WindowWithPickers;
  if (typeof win.showDirectoryPicker !== "function") return;
  ev.preventDefault();
  try {
    const handle = await win.showDirectoryPicker({ mode: "read" });
    const entries = await collectEntriesFromDirectoryHandle(handle);
    await mountUserEntries(entries);
  } catch (err) {
    if (!(err instanceof Error) || err.name !== "AbortError") {
      logLine(`Folder load failed: ${errorMessage(err)}`);
    }
  }
}

async function importUserSaves(fileList: FileList | null): Promise<void> {
  if (!Host || !fileList?.length) return;
  for (const file of Array.from(fileList)) {
    try {
      const data = new Uint8Array(await file.arrayBuffer());
      const target = importSaveFile(Host.FS, file.name, data);
      logLine(`Imported save ${target} (${data.byteLength} bytes)`);
    } catch (err) {
      logLine(`Save import failed (${file.name}): ${errorMessage(err)}`);
    }
  }
  Host.syncSaves();
}

function downloadSaves(): void {
  if (!Host) return;
  const bundle = exportSaveFiles(Host.FS);
  const names = Object.keys(bundle);
  if (!names.length) {
    logLine("No save files in /saves yet.");
    return;
  }
  const blob = new Blob([JSON.stringify(bundle)], { type: "application/json" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = "openbof-saves.json";
  a.click();
  URL.revokeObjectURL(a.href);
  logLine(`Exported ${names.length} save file(s).`);
}

async function selectGraphicsBackend(preferred: RendererKind | "auto"): Promise<void> {
  const canvas = requireEl<HTMLCanvasElement>("canvas");
  const nav = navigator as Navigator & { gpu?: WebGpuInterfaceLike };
  if (ActiveBackend.presenter) {
    ActiveBackend.presenter.destroy();
  }
  ActiveBackend = await probeWebGpuBackend({
    preferredRenderer: preferred,
    gpu: nav.gpu ?? null,
    canvas: canvas as unknown as WebGpuCanvasLike,
  });
  Host?.setBackend(ActiveBackend.backend, ActiveBackend.wgslReady);
  presentActiveFrame();
  updateHud();
  logLine(`Graphics backend: ${ActiveBackend.backend} (${ActiveBackend.reason}).`);
}

async function applySourcesToml(text: string): Promise<void> {
  if (!Host) return;
  const cfg = parseAndValidateSourcesToml(text);
  activeConfig = cfg;
  await selectGraphicsBackend(cfg.runtime.renderer);
  logLine(`Loaded sources.toml (schema ${cfg.schema}, renderer=${cfg.runtime.renderer}).`);

  const discTarget = cfg.disc.url || cfg.disc.manifest;
  if (discTarget) {
    try {
      const mount = await fetchDiscSourceFromUrl({
        url: discTarget,
        format: cfg.disc.url ? cfg.disc.format : "manifest",
        sha256: cfg.disc.sha256 ?? "",
        entryCue: cfg.disc.entry_cue ?? "",
        extractorWasmUrl: cfg.disc.extractor_wasm_url ?? "",
        cacheMode: cfg.disc.cache,
        fs: Host.FS,
        mountRoot: "/disc",
        onProgress: (label, loaded, total) => setProgress(label, loaded, total),
      });
      mountResolvedDisc(mount);
    } catch (err) {
      logLine(`Disc mount failed: ${errorMessage(err)}`);
    }
  }

  for (const mod of cfg.mods) {
    if (!mod.enabled) continue;
    const res = await fetchWithProgressAndCache({
      url: mod.url,
      expectedSha256: mod.sha256,
      cacheMode: cfg.disc.cache,
      onProgress: (loaded, total) => setProgress(`mod:${mod.id}`, loaded, total),
    });
    writeAndMountBytes(`${mod.id}.zip`, res.bytes);
  }

  for (const cat of cfg.catalogs) {
    const res = await fetchWithProgressAndCache({
      url: cat.url,
      expectedSha256: cat.sha256,
      cacheMode: cfg.disc.cache,
      onProgress: (loaded, total) => setProgress(`catalog:${cat.id}`, loaded, total),
    });
    ensureUserDir(Host);
    Host.FS.writeFile(`/user/${cat.id}.toml`, res.bytes);
    logLine(`Loaded catalog ${cat.id} (${res.bytes.byteLength} bytes, cache=${res.fromCache}).`);
  }
  requireEl("progress-wrap").hidden = true;
}

async function loadSourceFromUrl(rawUrl: string): Promise<void> {
  if (!Host) return;
  const trimmed = String(rawUrl || "").trim();
  if (!trimmed) return;
  try {
    assertSafeUrl(trimmed, "source URL");
    const lower = ((trimmed.split("?")[0] ?? "").split("#")[0] ?? "").toLowerCase();
    if (lower.endsWith(".toml")) {
      const res = await fetchWithProgressAndCache({
        url: trimmed,
        cacheMode: "none",
        onProgress: (loaded, total) => setProgress("sources.toml", loaded, total),
      });
      await applySourcesToml(new TextDecoder().decode(res.bytes));
      return;
    }
    if (lower.endsWith(".pk4")) {
      const res = await fetchWithProgressAndCache({
        url: trimmed,
        cacheMode: activeConfig?.disc?.cache ?? "indexeddb",
        onProgress: (loaded, total) => setProgress("mod", loaded, total),
      });
      const name = lower.slice(lower.lastIndexOf("/") + 1) || "mod.pk4";
      writeAndMountBytes(name, res.bytes);
      return;
    }
    const mount = await fetchDiscSourceFromUrl({
      url: trimmed,
      format: activeConfig?.disc?.format ?? "auto",
      entryCue: activeConfig?.disc?.entry_cue ?? "",
      extractorWasmUrl: activeConfig?.disc?.extractor_wasm_url ?? "",
      cacheMode: activeConfig?.disc?.cache ?? "indexeddb",
      fs: Host.FS,
      mountRoot: "/disc",
      onProgress: (label, loaded, total) => setProgress(label, loaded, total),
    });
    mountResolvedDisc(mount);
  } catch (err) {
    logLine(`URL load failed (${trimmed}): ${errorMessage(err)}`);
  } finally {
    requireEl("progress-wrap").hidden = true;
  }
}

async function loadSourcesToml(url = "./sources.toml"): Promise<void> {
  let response: Response;
  try {
    response = await fetch(url, { cache: "no-store" });
  } catch {
    return;
  }
  if (!response.ok) {
    if (url === "./sources.toml") {
      logLine("No ./sources.toml found. Enter a URL, pick files/folder, or drag-and-drop.");
    } else {
      logLine(`Failed to fetch ${url} (HTTP ${response.status}).`);
    }
    return;
  }

  try {
    await applySourcesToml(await response.text());
  } catch (err) {
    logLine(`Invalid ${url}: ${errorMessage(err)}`);
  }
}

async function boot(): Promise<void> {
  const canvas = requireEl<HTMLCanvasElement>("canvas");
  const win = window as WindowWithPickers;
  const factory = win.createEngine ?? win.createOpenBOF;
  if (!factory) {
    throw new Error("Missing WASM factory export (createEngine / createOpenBOF)");
  }

  // Probe WebGPU/WGSL capability before initializing WebGL2 context so the canvas context
  // locks to WebGPU when supported and falls back seamlessly to WebGL2 otherwise.
  const nav = navigator as Navigator & { gpu?: WebGpuInterfaceLike };
  ActiveBackend = await probeWebGpuBackend({
    preferredRenderer: "auto",
    gpu: nav.gpu ?? null,
    canvas: canvas as unknown as WebGpuCanvasLike,
  });

  const rawMod = await factory({ canvas: ActiveBackend.backend === "webgpu" ? null : canvas });
  Host = bindWasmModule(rawMod);
  Host.init(1280, 720);
  Host.setBackend(ActiveBackend.backend, ActiveBackend.wgslReady);
  presentActiveFrame();

  requireEl("badge").textContent = "Ready";
  for (const id of ["btn-run", "btn-step", "btn-sync", "btn-export"]) {
    requireEl<HTMLButtonElement>(id).disabled = false;
  }
  updateHud();
  logLine(`OpenBOF WASM initialized (backend=${ActiveBackend.backend}, reason=${ActiveBackend.reason}).`);
  try {
    const query = parseSourceQueryParams(window.location.search);
    const urlInput = requireEl<HTMLInputElement>("source-url");
    if (query.sourcesUrl) {
      urlInput.value = query.sourcesUrl;
      await loadSourcesToml(query.sourcesUrl);
    } else if (query.sourceUrl) {
      urlInput.value = query.sourceUrl;
      await loadSourceFromUrl(query.sourceUrl);
    } else {
      await loadSourcesToml();
    }
  } catch (err) {
    logLine(`Invalid query parameter: ${errorMessage(err)}`);
    await loadSourcesToml();
  }

  requireEl<HTMLButtonElement>("btn-run").addEventListener("click", () => {
    if (running) {
      running = false;
      requireEl("btn-run").textContent = "Start";
      cancelAnimationFrame(rafId);
    } else {
      startLoop();
    }
  });
  requireEl<HTMLButtonElement>("btn-step").addEventListener("click", () => {
    if (!Host) return;
    Host.stepTicks(1);
    presentActiveFrame();
    updateHud();
  });
  requireEl<HTMLButtonElement>("btn-sync").addEventListener("click", () => {
    if (!Host) return;
    Host.syncSaves();
    logLine("Synced /saves to persistent storage.");
  });
  requireEl<HTMLButtonElement>("btn-export").addEventListener("click", downloadSaves);
  requireEl<HTMLFormElement>("url-form").addEventListener("submit", (ev) => {
    ev.preventDefault();
    void loadSourceFromUrl(requireEl<HTMLInputElement>("source-url").value);
  });
  requireEl<HTMLInputElement>("file-input").addEventListener("change", (ev) => {
    const target = ev.target as HTMLInputElement | null;
    void mountUserFiles(target?.files ?? null);
  });
  requireEl<HTMLInputElement>("folder-input").addEventListener("click", (ev) => {
    void pickDiscFolder(ev);
  });
  requireEl<HTMLInputElement>("folder-input").addEventListener("change", (ev) => {
    const target = ev.target as HTMLInputElement | null;
    void mountUserFiles(target?.files ?? null);
  });
  requireEl<HTMLInputElement>("save-input").addEventListener("change", (ev) => {
    const target = ev.target as HTMLInputElement | null;
    void importUserSaves(target?.files ?? null);
  });

  const dz = requireEl("dropzone");
  dz.addEventListener("dragover", (ev) => {
    ev.preventDefault();
    dz.classList.add("dragging");
  });
  dz.addEventListener("dragleave", () => dz.classList.remove("dragging"));
  dz.addEventListener("drop", async (ev) => {
    ev.preventDefault();
    dz.classList.remove("dragging");
    try {
      const entries = await collectEntriesFromDataTransfer(ev.dataTransfer);
      await mountUserEntries(entries);
    } catch (err) {
      logLine(`Drop load failed: ${errorMessage(err)}`);
    }
  });

  window.addEventListener("keydown", (ev) => {
    const bit = KEY_BITS.get(ev.code);
    if (bit) heldKeys |= bit;
  });
  window.addEventListener("keyup", (ev) => {
    const bit = KEY_BITS.get(ev.code);
    if (bit) heldKeys &= ~bit;
  });
  window.addEventListener("beforeunload", () => {
    ActiveBackend.presenter?.destroy();
    if (Host) {
      Host.syncSaves();
      Host.shutdown();
    }
  });
}

if (typeof document !== "undefined") {
  boot().catch((err: unknown) => {
    requireEl("badge").textContent = "Error";
    logLine(`Boot failed: ${String(err)}`);
  });
}
