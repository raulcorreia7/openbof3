// OpenBOF Web Theater frontend orchestrator.
import {
  collectEntriesFromDataTransfer,
  collectEntriesFromFiles,
  detectArchiveFormat,
  extractAndMountDisc,
  fetchDiscSourceFromUrl,
  resolveDiscMount,
  stageEntriesToVFS,
  type ArchiveEntry,
  type DiscMountResult,
  type MountedDiscResult,
} from "./archive_extractor.ts";
import { createWebAudioWorkletController, type WebAudioWorkletController } from "./audio_worklet.ts";
import { createDevConsole, type DevConsoleController } from "./dev_console.ts";
import {
  forgetOpfsDiscCache,
  formatCacheQuotaBadge,
  loadDiscCachePreferences,
  loadOpfsDiscEntries,
  probeOpfsDiscCache,
  queryStorageQuota,
  saveDiscCachePreferences,
  saveDiscToOpfsCache,
  type CachedDiscManifest,
  type DiscCachePreferences,
} from "./disc_cache.ts";
import { type EmbedBridgeOptions, installEmbedBridge, isEmbedMode } from "./embed.ts";
import {
  entriesFromHandles,
  readTrackFile,
  forgetSavedSource,
  hasGrantedReadPermission,
  loadSavedSource,
  pickerSupport,
  pickSourceHandles,
  saveSourceHandles,
  type SavedSource,
  type SourceHandle,
} from "./handle_store.ts";
import {
  describeGamepads,
  INPUT_BITS,
  type KeyPreset,
  normalizeTurbo,
  pollGamepadMask,
  playerShortcut,
  TURBO_FACTORS,
  KeyboardInput,
  type TurboFactor,
} from "./input.ts";
import { createModal, type ModalController } from "./modal.ts";
import {
  copyTextToClipboard,
  type QrMatrixReply,
  readTextFromClipboard,
  renderQrMatrixToCanvas,
  type SaveShareExportReply,
  type SaveShareImportReply,
} from "./save_share.ts";
import {
  assertSafeUrl,
  exportSaveFiles,
  fetchWithProgressAndCache,
  importSaveFile,
  parseAndValidateSourcesToml,
  parseSourceQueryParams,
  type RendererKind,
  type SourcesConfig,
} from "./sources_loader.ts";
import { createTouchPad, type TouchPadController } from "./touch_pad.ts";
import {
  bindWasmModule,
  createRuntimeReadyGate,
  resolveEngineFactory,
  type RuntimeReadyGate,
  type WebHostBindings,
} from "./wasm_host.ts";
import {
  probeWebGpuBackend,
  type WebGpuCanvasLike,
  type WebGpuInterfaceLike,
  type WebGraphicsBackendSelection,
} from "./webgpu_presenter.ts";

interface WebCameraTelemetry {
  x: number;
  y: number;
  z: number;
  yaw: number;
  pitch: number;
  distance: number;
  active: boolean;
}

interface WebRuntimeStatus {
  tick_hz?: number;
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
  snapshot_ok?: boolean;
  rewind_frames: number;
  idbfs_mounted?: boolean;
  input_mask?: number;
  game_module_loaded?: boolean;
  last_error?: string;
}

interface AppState {
  host: WebHostBindings | null;
  audio: WebAudioWorkletController | null;
  runtimeGate: RuntimeReadyGate | null;
  backend: WebGraphicsBackendSelection;
  config: SourcesConfig | null;
  cachedManifest: CachedDiscManifest | null;
  cachePrefs: DiscCachePreferences;
  savedSource: SavedSource | null;
  keyboard: KeyboardInput | null;
  touchPad: TouchPadController | null;
  devConsole: DevConsoleController | null;
  resetModal: ModalController | null;
  controlsModal: ModalController | null;
  running: boolean;
  muted: boolean;
  turbo: TurboFactor;
  rafId: number;
  toastTimer: number;
  barTimer: number;
  mountedSources: string[];
}

const state: AppState = {
  host: null,
  audio: null,
  runtimeGate: null,
  backend: { backend: "webgl2", wgslReady: false, presenter: null, reason: "uninitialized" },
  config: null,
  cachedManifest: null,
  cachePrefs: { rememberDisc: true, autoLaunchCached: true },
  savedSource: null,
  keyboard: null,
  touchPad: null,
  devConsole: null,
  resetModal: null,
  controlsModal: null,
  running: false,
  muted: false,
  turbo: 1,
  rafId: 0,
  toastTimer: 0,
  barTimer: 0,
  mountedSources: [],
};

const ENABLE_ON_BOOT_IDS = [
  "btn-run",
  "btn-step",
  "btn-reset",
  "btn-quick-save",
  "btn-quick-load",
  "btn-screenshot",
  "btn-sync",
  "btn-export",
  "btn-save-share-copy",
  "btn-save-share-import",
  "drawer-btn-quick-save",
  "drawer-btn-quick-load",
  "drawer-btn-screenshot",
  "m-btn-run",
  "m-btn-quick-save",
] as const;

// Browsers bind a canvas to one context type for its lifetime.
let glCanvas: HTMLCanvasElement;
let backendRequest = 0;

function el<T extends HTMLElement = HTMLElement>(id: string): T {
  const node = document.getElementById(id);
  if (!node) throw new Error(`Missing DOM element #${id}`);
  return node as T;
}

function setText(id: string, value: string): void {
  const node = document.getElementById(id);
  if (node) node.textContent = value;
}

function errorMessage(err: unknown): string {
  return err instanceof Error ? err.message : String(err);
}

function logLine(msg: string): void {
  const pre = el<HTMLPreElement>("log");
  pre.textContent = `${pre.textContent ?? ""}${msg}\n`.slice(-6000);
  pre.scrollTop = pre.scrollHeight;
}

function showToast(msg: string): void {
  const node = el("toast");
  node.textContent = msg;
  node.classList.remove("hidden");
  window.clearTimeout(state.toastTimer);
  state.toastTimer = window.setTimeout(() => node.classList.add("hidden"), 2600);
}

function setProgress(label: string, loaded: number, total: number): void {
  const wrap = el("progress-wrap");
  const bar = el<HTMLProgressElement>("progress-bar");
  wrap.classList.remove("hidden");
  if (total > 0) {
    const pct = Math.min(100, Math.round((loaded / total) * 100));
    bar.value = pct;
    setText("progress-label", label);
    setText("progress-pct", `${pct}%`);
    return;
  }
  bar.removeAttribute("value");
  setText("progress-label", `${label} (${loaded} B)`);
  setText("progress-pct", "");
}

function clearProgress(): void {
  el("progress-wrap").classList.add("hidden");
}

function recordMountedSource(label: string): void {
  if (!state.mountedSources.includes(label)) state.mountedSources.push(label);
  const list = el("sources-list");
  list.replaceChildren();
  for (const item of state.mountedSources) {
    const li = document.createElement("li");
    li.textContent = item;
    list.appendChild(li);
  }
  setText("pill-disc", `Mounted: ${state.mountedSources.length}`);
  el("pill-disc").className = "pill pill-ok";
}

function readStatus(): WebRuntimeStatus | null {
  if (live) return live.status ?? null;
  if (!state.host) return null;
  try {
    return JSON.parse(state.host.statusJson()) as WebRuntimeStatus;
  } catch {
    return null;
  }
}

function formatBackendLabel(st: WebRuntimeStatus): string {
  if (st.webgpu_active || (!live && state.backend.backend === "webgpu")) {
    return st.wgsl_ready || state.backend.wgslReady ? "WebGPU (WGSL)" : "WebGPU";
  }
  if (st.webgl_active) return "WebGL2";
  return st.driver || st.backend || "-";
}

function formatRuntimeMode(cfg: SourcesConfig): string {
  const flags: string[] = [];
  if (cfg.runtime.vanilla) flags.push("vanilla");
  if (cfg.runtime.dev_mode) flags.push("dev");
  flags.push(`${cfg.runtime.threads}t`);
  return flags.join(" / ");
}

function updateHud(): void {
  const st = readStatus();
  if (!st) return;
  const backendLabel = formatBackendLabel(st);
  const storage = st.idbfs_mounted ? "IDBFS" : "MEMFS";
  setText("stat-backend", backendLabel);
  setText("stat-phase", st.phase || "-");
  setText("stat-ticks", String(st.ticks));
  setText("stat-entities", `${st.entities ?? 0} (${st.actors ?? 0} actors)`);
  setText("stat-draws", `${st.draw_calls ?? 0} (${st.vertices ?? 0}v)`);
  setText("stat-packs", String(st.packs_mounted));
  setText("stat-rewind", String(st.rewind_frames));
  setText("stat-storage", storage);
  setText("stat-input", `0x${(st.input_mask ?? 0).toString(16)}`);
  setText("stat-digest", st.digest ? st.digest.slice(0, 12) : "-");
  setText("pill-backend", `Renderer: ${backendLabel}`);
  setText("pill-storage", `Storage: ${storage}`);
  setText("telemetry-pill", `${st.phase || "Idle"} | ${st.ticks}t`);
  if (state.config) {
    setText("stat-locale", state.config.runtime.locale);
    setText("stat-mode", formatRuntimeMode(state.config));
  }
}

function refreshFrame(): void {
  if (live) return;
  const host = state.host;
  if (!host) return;
  const presenter = state.backend.presenter;
  if (presenter) host.renderToWebGpu(presenter);
  updateHud();
}

function combinedInputMask(pads = navigator.getGamepads?.() ?? []): number {
  const keyMask = (live ? state.keyboard?.consume() : state.keyboard?.mask()) ?? 0;
  const touchMask = state.touchPad?.consume() ?? 0;
  return keyMask | touchMask | pollGamepadMask(pads, swapFace);
}

function loopFrame(now: number): void {
  if (live) {
    pollPlayer(live, now);
    state.rafId = requestAnimationFrame(loopFrame);
    return;
  }
  if (!state.running || !state.host) return;
  const input = combinedInputMask();
  state.host.pushInput(input);
  state.host.stepTicks(input & INPUT_BITS.l3 ? Math.max(2, state.turbo) : state.turbo);
  state.audio?.pumpPcm((maxFrames) => state.host?.drainPcm(maxFrames) ?? null);
  refreshFrame();
  state.rafId = window.requestAnimationFrame(loopFrame);
}

function syncRunButtons(): void {
  const label = state.running ? "Pause" : "Start";
  setText("btn-run", label);
  setText("m-btn-run", label);
}

function enterTheaterMode(): void {
  el("drop-overlay").classList.add("hidden");
  document.body.classList.add("theater-active");
  setDrawerOpen(false);
}

function setRunning(running: boolean): void {
  if (state.running === running || !state.host || (live && !live.status)) return;
  state.running = running;
  if (live) {
    // The local worker's animation loop also polls the controller while paused.
    live.previous = performance.now();
    live.credit = 0;
    live.blocked = combinedInputMask();
    if (!running) {
      controlPlayer(live, "pause");
      state.audio?.reset();
    }
  } else {
    state.host.setPaused(!running);
    if (running) state.rafId = requestAnimationFrame(loopFrame);
    else cancelAnimationFrame(state.rafId);
  }
  syncRunButtons();
  syncPlayerFocus(running);
}

let padEnabled = false;

function syncPadVisibility(): void {
  const blocked = document.body.classList.contains("drawer-open") || state.resetModal?.isOpen() || state.controlsModal?.isOpen();
  const theater = document.body.classList.contains("theater-active");
  const visible = padEnabled && theater && !blocked;
  state.touchPad?.setVisible(visible && !state.running ? "paused" : visible);
}

function syncPlayerFocus(running: boolean): void {
  if (running) {
    if (!live?.studio) void state.audio?.start();
    enterTheaterMode();
    el("canvas").focus();
  } else {
    state.keyboard?.releaseAll();
    syncPadVisibility();
  }
  state.audio?.setPaused(!running || Boolean(live?.studio));
  if (running && live?.studio) reportPlayer(live);
}

function setDrawerOpen(open: boolean): void {
  document.body.classList.toggle("drawer-open", open);
  el("drawer").toggleAttribute("inert", !open);
  el("btn-drawer").setAttribute("aria-expanded", String(open));
  el("m-btn-drawer").classList.toggle("active", open);
  syncPadVisibility();
}

function setBarRevealed(revealed: boolean): void {
  document.body.classList.toggle("bar-revealed", revealed);
  el("btn-bar-reveal").setAttribute("aria-expanded", String(revealed));
  window.clearTimeout(state.barTimer);
  if (revealed) {
    state.barTimer = window.setTimeout(() => setBarRevealed(false), 4500);
  }
}

function setTurbo(next: TurboFactor): void {
  state.turbo = next;
  for (const btn of document.querySelectorAll<HTMLButtonElement>("[data-turbo]")) {
    const active = Number(btn.dataset.turbo) === next;
    btn.classList.toggle("active", active);
    btn.setAttribute("aria-pressed", String(active));
  }
  setText("m-btn-turbo", `${next}x`);
  el("m-btn-turbo").classList.toggle("active", next > 1);
}

function cycleTurbo(): void {
  const idx = TURBO_FACTORS.indexOf(state.turbo);
  setTurbo(TURBO_FACTORS[(idx + 1) % TURBO_FACTORS.length] ?? 1);
}

function toggleMute(): void {
  state.muted = !state.muted;
  state.host?.setMuted(state.muted);
  state.audio?.setMuted(state.muted);
  const label = state.muted ? "Unmute" : "Mute";
  for (const id of ["btn-mute", "m-btn-mute"]) {
    const btn = el(id);
    btn.textContent = label;
    btn.classList.toggle("active", state.muted);
    btn.setAttribute("aria-pressed", String(state.muted));
  }
  showToast(state.muted ? "Audio muted" : "Audio unmuted");
}

function selectedSlot(): number {
  const raw = Number(el<HTMLSelectElement>("quick-slot").value);
  return Number.isInteger(raw) && raw >= 0 && raw <= 3 ? raw : 0;
}

async function saveQuickSlot(): Promise<void> {
  if (!state.host) return;
  const slot = selectedSlot();
  showToast(`Saving slot ${slot + 1}`);
  const notice = state.toastTimer;
  const result = await state.host.quickSave(slot);
  const messages = {
    saved: `Saved slot ${slot + 1}`,
    session: `Slot ${slot + 1} is available only in this tab. Export saves before leaving.`,
    unavailable: `Quick save slot ${slot + 1} unavailable`,
  };
  logLine(messages[result]);
  if (state.toastTimer === notice) showToast(messages[result]);
  updateHud();
}

function loadQuickSlot(): void {
  if (!state.host) return;
  const slot = selectedSlot();
  const ok = state.host.quickLoad(slot);
  if (ok) refreshFrame();
  const msg = ok ? `Loaded slot ${slot + 1}` : `Quick load slot ${slot + 1} empty`;
  logLine(msg);
  showToast(msg);
}

async function syncSaves(): Promise<void> {
  if (!state.host) return;
  const saved = await state.host.syncSaves();
  const msg = saved ? "Saves synced" : "Browser storage unavailable. Export saves before leaving.";
  logLine(msg);
  showToast(msg);
}

function capturePngScreenshot(): void {
  refreshFrame();
  const canvas = el<HTMLCanvasElement>("canvas");
  const stamp = new Date().toISOString().replace(/[:.]/g, "-");
  const download = (url: string, revoke: boolean): void => {
    const link = document.createElement("a");
    link.href = url;
    link.download = `openbof-${stamp}.png`;
    link.click();
    if (revoke) URL.revokeObjectURL(url);
    showToast("PNG screenshot downloaded");
  };
  if (typeof canvas.toBlob === "function") {
    canvas.toBlob((blob) => {
      if (blob) download(URL.createObjectURL(blob), true);
    }, "image/png");
    return;
  }
  download(canvas.toDataURL("image/png"), false);
}

async function selectGraphicsBackend(preferred: RendererKind | "auto"): Promise<void> {
  const request = ++backendRequest;
  const current = el<HTMLCanvasElement>("canvas");
  const surface = glCanvas.cloneNode(false) as HTMLCanvasElement;
  const nav = navigator as Navigator & { gpu?: WebGpuInterfaceLike };
  const next = await probeWebGpuBackend({
    preferredRenderer: preferred,
    gpu: nav.gpu ?? null,
    canvas: surface as unknown as WebGpuCanvasLike,
  });
  if (live || request !== backendRequest || !current.isConnected) {
    next.presenter?.destroy();
    return;
  }
  const canvas = next.presenter ? surface : glCanvas;
  if (current !== canvas) current.replaceWith(canvas);
  state.backend.presenter?.destroy();
  state.backend = next;
  state.host?.setBackend(state.backend.backend, state.backend.wgslReady);
  refreshFrame();
  logLine(`Graphics backend: ${state.backend.backend} (${state.backend.reason}).`);
}

const DISPLAY_PREFS = "openbof3.display.v1";

function restoreDisplayPreferences(): void {
  try {
    const saved = JSON.parse(localStorage.getItem(DISPLAY_PREFS) ?? "null");
    if (!saved || typeof saved !== "object") return;
    for (const key of ["preset", "aspect"]) {
      const field = el<HTMLSelectElement>(key + "-select");
      if (Array.from(field.options).some(option => option.value === saved[key])) field.value = saved[key];
    }
    for (const input of el("display-effects").querySelectorAll("input")) {
      if (typeof saved[input.name] === "boolean") input.checked = saved[input.name];
    }
  } catch {
    // The browser may block storage or hold an invalid record.
    return;
  }
  const options = displayOptions();
  state.host?.dispatchEmbed(JSON.stringify({ type: "embed:apply-settings", ...options }));
  refreshFrame();
}

function displayOptions() {
  const preset = el<HTMLSelectElement>("preset-select").value;
  const aspect = el<HTMLSelectElement>("aspect-select");
  const effects = el("display-effects");
  effects.hidden = preset === "vanilla";
  aspect.classList.toggle("hidden", effects.hidden);
  for (const label of aspect.labels) label.hidden = effects.hidden;
  const lights = effects.querySelector<HTMLInputElement>('[name="localLights"]')!;
  effects.querySelector<HTMLInputElement>('[name="lightShadows"]')!.disabled = !lights.checked;
  const flags: Record<string, boolean> = {};
  for (const input of effects.querySelectorAll("input")) flags[input.name] = input.checked;
  return { preset, aspect: effects.hidden ? "4:3" : aspect.value, ...flags };
}

function showDisplayResult(reply: Record<string, unknown>): void {
  if (!reply.ok) return showToast(String(reply.error ?? "Display settings unavailable"));
  const message = reply.settingsApplied ? "Applied" : "Available settings";
  showToast(`${message} · ${reply.preset} · ${reply.aspect} · ${reply.backend}`);
}

async function applyDisplaySettings(changeBackend: boolean): Promise<void> {
  const options = displayOptions();
  if (!changeBackend) {
    try {
      // Vanilla uses 4:3 temporarily. Remember the player's enhanced aspect.
      const aspect = el<HTMLSelectElement>("aspect-select").value;
      localStorage.setItem(DISPLAY_PREFS, JSON.stringify({ ...options, aspect }));
    } catch (error) {
      logLine(`Display preferences could not be saved: ${errorMessage(error)}`);
    }
  }
  if (live) {
    if (!live.status || live.studio) return;
    live.busy = true;
    live.worker.postMessage({ action: "display", serial: ++live.serial, settings: options });
    return;
  }
  if (changeBackend) await selectGraphicsBackend(el<HTMLSelectElement>("backend-select").value as RendererKind | "auto");
  if (!state.host || live) return;
  const message = JSON.stringify({ type: "embed:apply-settings", ...options });
  const reply = JSON.parse(state.host.dispatchEmbed(message));
  refreshFrame();
  showDisplayResult(reply);
}

async function waitForRuntimeReady(): Promise<boolean> {
  if (!state.runtimeGate) return false;
  await state.runtimeGate.waitForReady();
  return state.host !== null;
}

function ensureUserDir(host: WebHostBindings): void {
  if (!host.FS.analyzePath("/user").exists) host.FS.mkdir("/user");
}

function writeAndMountBytes(name: string, bytes: Uint8Array): boolean {
  if (!state.host || !state.runtimeGate?.isReady()) return false;
  ensureUserDir(state.host);
  const safeName = name.replace(/[^a-zA-Z0-9._-]/g, "_");
  const target = `/user/${safeName}`;
  state.host.FS.writeFile(target, bytes);
  const ok = state.host.mountPackFile(target);
  logLine(ok ? `Mounted ${safeName} (${bytes.byteLength} bytes)` : `Failed to mount ${safeName}`);
  if (ok) recordMountedSource(safeName);
  updateHud();
  return ok;
}

function mountResolvedDisc(mount: MountedDiscResult): void {
  if (!state.host) return;
  const target = mount.bfsPath || mount.folderPath || mount.cuePath;
  const ok = target ? state.host.mountPackFile(target) : false;
  const detail = mount.kind === "folder" ? `${mount.fileCount} file(s)` : `${mount.tracks.length} track(s)`;
  const cacheNote = mount.fromExtractedCache ? ", cache hit" : "";
  logLine(
    ok
      ? `Mounted ${mount.kind || mount.format} ${target} (${detail}, ${mount.totalBytes} B${cacheNote})`
      : `Failed to mount ${mount.kind || mount.format} ${target}`,
  );
  if (ok) {
    recordMountedSource(`${mount.kind || mount.format}: ${target}`);
    setRunning(true);
  }
  updateHud();
}

async function mountArchiveEntry(entry: ArchiveEntry, fmt: "7z" | "zip"): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host) return;
  try {
    const mount = await extractAndMountDisc({
      bytes: entry.data,
      name: entry.path,
      format: fmt,
      entryCue: state.config?.disc?.entry_cue ?? "",
      extractorWasmUrl: state.config?.disc?.extractor_wasm_url ?? "",
      cacheMode: state.config?.disc?.cache ?? "indexeddb",
      fs: state.host.FS,
      mountRoot: "/disc",
      onProgress: (loaded, total) => setProgress(`extract:${entry.path}`, loaded, total),
    });
    mountResolvedDisc(mount);
  } catch (err) {
    logLine(`Archive mount failed (${entry.path}): ${errorMessage(err)}`);
  } finally {
    clearProgress();
  }
}

interface MountUserEntriesOptions {
  sourceName?: string;
  persistToOpfs?: boolean;
}

function deriveDiscCacheName(mount: DiscMountResult, entries: readonly ArchiveEntry[], explicit?: string): string {
  if (explicit && explicit.trim()) return explicit.trim();
  const target = mount.bfsPath || mount.folderPath || mount.cuePath || "";
  const leaf = target.split("/").filter(Boolean).pop();
  if (leaf && leaf !== "disc") return leaf;
  return entries[0]?.path.split("/")[0] || "Local disc";
}

async function persistDiscEntriesToOpfs(
  entries: readonly ArchiveEntry[],
  mount: DiscMountResult,
  sourceName?: string,
): Promise<void> {
  try {
    const entryPath = mount.bfsPath || mount.folderPath || mount.cuePath || "";
    const manifest = await saveDiscToOpfsCache({
      name: deriveDiscCacheName(mount, entries, sourceName),
      kind: mount.kind === "folder" ? "folder" : "image",
      entryPath,
      entries,
      onProgress: (loaded, total) => setProgress("Caching disc to OPFS", loaded, total),
    });
    if (manifest) {
      state.cachedManifest = manifest;
      syncResumeBanner();
      await refreshCacheQuotaBadge();
      logLine(`Cached ${manifest.name} to OPFS (${manifest.files.length} file(s), ${manifest.totalBytes} B).`);
    }
  } catch (err) {
    logLine(`OPFS cache write skipped: ${errorMessage(err)}`);
  } finally {
    clearProgress();
  }
}

async function mountUserEntries(entries: ArchiveEntry[], options: MountUserEntriesOptions = {}): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host || !entries.length) return;
  const discEntries: ArchiveEntry[] = [];
  for (const entry of entries) {
    const lower = entry.path.toLowerCase();
    if (lower.endsWith(".pk4")) {
      writeAndMountBytes(entry.path, entry.data);
      continue;
    }
    if (lower.endsWith("sources.toml")) {
      await applySourcesToml(new TextDecoder().decode(entry.data));
      continue;
    }
    const fmt = detectArchiveFormat(entry.path, entry.data, "auto");
    if (fmt === "7z" || fmt === "zip") {
      await mountArchiveEntry(entry, fmt);
      continue;
    }
    discEntries.push(entry);
  }
  if (!discEntries.length) return;
  try {
    const { stagedFiles } = stageEntriesToVFS(state.host.FS, discEntries, "/disc");
    const mount = resolveDiscMount(state.host.FS, stagedFiles, {
      mountRoot: "/disc",
      entryCue: state.config?.disc?.entry_cue ?? "",
    });
    mountResolvedDisc({ ...mount, format: "local", fromExtractedCache: false });
    if (options.persistToOpfs !== false && state.cachePrefs.rememberDisc) {
      await persistDiscEntriesToOpfs(discEntries, mount, options.sourceName);
    }
  } catch (err) {
    logLine(`Disc staging failed: ${errorMessage(err)}`);
  }
}

function dataTrack<T extends { name: string }>(files: readonly T[]): T | undefined {
  if (files.some((file) => !/\.(bin|iso|cue)$/i.test(file.name))) return;
  const tracks = files.filter((file) => /\.(bin|iso)$/i.test(file.name));
  if (tracks.length > 1) throw new Error("Select just the BIN or ISO data track.");
  return tracks[0];
}

async function mountHandles(handles: readonly SourceHandle[], sourceName: string): Promise<void> {
  const track = handles.every((h) => h.kind === "file") ? dataTrack(handles) : undefined;
  if (track?.kind === "file") {
    return openPlayer(await readTrackFile(track));
  }
  await mountUserEntries(await entriesFromHandles(handles), { sourceName });
}

async function mountUserFiles(fileList: FileList | null): Promise<void> {
  try {
    if (fileList && !fileList[0]?.webkitRelativePath) {
      const track = dataTrack(Array.from(fileList));
      if (track) return openPlayer(track);
    }
    await mountUserEntries(await collectEntriesFromFiles(fileList));
  } catch (err) {
    logLine(`File load failed: ${errorMessage(err)}`);
    showToast(errorMessage(err));
  }
}

function syncCachePrefsUi(): void {
  const { rememberDisc, autoLaunchCached } = state.cachePrefs;
  el<HTMLInputElement>("chk-remember-disc").checked = rememberDisc;
  el<HTMLInputElement>("drawer-chk-remember-disc").checked = rememberDisc;
  el<HTMLInputElement>("chk-auto-launch").checked = autoLaunchCached;
  el<HTMLInputElement>("drawer-chk-auto-launch").checked = autoLaunchCached;
}

function updateCachePrefs(patch: Partial<DiscCachePreferences>): void {
  state.cachePrefs = { ...state.cachePrefs, ...patch };
  saveDiscCachePreferences(state.cachePrefs);
  syncCachePrefsUi();
}

async function refreshCacheQuotaBadge(): Promise<void> {
  const quota = await queryStorageQuota();
  const label = formatCacheQuotaBadge(state.cachedManifest, quota);
  const pillClass = state.cachedManifest ? "pill pill-ok" : "pill pill-muted";
  for (const id of ["pill-cache", "drawer-cache-badge"]) {
    const node = document.getElementById(id);
    if (!node) continue;
    node.textContent = label;
    node.className = pillClass;
  }
}

function syncResumeBanner(): void {
  const banner = el("resume-banner");
  const hasCached = Boolean(state.cachedManifest || state.savedSource);
  el<HTMLButtonElement>("drawer-btn-forget-cache").disabled = !hasCached;
  if (!hasCached) {
    banner.classList.add("hidden");
    return;
  }
  const label = state.cachedManifest
    ? `Resume: ${state.cachedManifest.name} (cached)`
    : `Resume: ${state.savedSource?.name ?? "Saved disc"}`;
  setText("btn-resume-source", label);
  banner.classList.remove("hidden");
}

function openChangeDiscOverlay(): void {
  closePlayer();
  setRunning(false);
  document.body.classList.remove("theater-active");
  el("drop-overlay").classList.remove("hidden");
  setDrawerOpen(false);
  el<HTMLButtonElement>("hero-select-files").focus();
}

async function forgetAllCachedDiscs(): Promise<void> {
  await Promise.all([forgetOpfsDiscCache(), forgetSavedSource()]);
  state.cachedManifest = null;
  state.savedSource = null;
  syncResumeBanner();
  await refreshCacheQuotaBadge();
  logLine("Cleared OPFS disc cache and saved file handles.");
  showToast("Cached disc forgotten");
}

async function pickWithHandleStore(kind: "files" | "directory", fallbackInputId: string): Promise<void> {
  const support = pickerSupport(window);
  const supported = kind === "directory" ? support.directory : support.files;
  if (!supported) {
    el<HTMLInputElement>(fallbackInputId).click();
    return;
  }
  try {
    const handles = await pickSourceHandles(window, kind);
    if (!handles.length) return;
    if (state.cachePrefs.rememberDisc) {
      await saveSourceHandles(handles);
      state.savedSource = await loadSavedSource();
      syncResumeBanner();
    }
    const sourceName = handles.length === 1 ? handles[0].name : `${handles.length} disc files`;
    await mountHandles(handles, sourceName);
  } catch (err) {
    if (!(err instanceof Error) || err.name !== "AbortError") {
      logLine(`Source picker failed: ${errorMessage(err)}`);
      showToast(errorMessage(err));
    }
  }
}

async function mountFromOpfsCache(manifest: CachedDiscManifest): Promise<boolean> {
  if (!(await waitForRuntimeReady())) return false;
  const entries = await loadOpfsDiscEntries(manifest);
  if (!entries || !entries.length) {
    await forgetOpfsDiscCache();
    state.cachedManifest = null;
    syncResumeBanner();
    await refreshCacheQuotaBadge();
    return false;
  }
  logLine(`Resuming ${manifest.name} from OPFS cache (${entries.length} file(s)).`);
  await mountUserEntries(entries, { sourceName: manifest.name, persistToOpfs: false });
  return true;
}

async function resumeSavedSource(): Promise<void> {
  if (!(await waitForRuntimeReady())) return;
  try {
    if (state.cachedManifest && (await mountFromOpfsCache(state.cachedManifest))) return;
    if (!state.savedSource) return;
    await mountHandles(state.savedSource.handles, state.savedSource.name);
  } catch (err) {
    logLine(`Resume failed: ${errorMessage(err)}`);
    showToast("Could not resume saved source");
  }
}

async function runAutoResumeStartup(): Promise<void> {
  if (!(await waitForRuntimeReady())) return;
  const [manifest, saved] = await Promise.all([probeOpfsDiscCache(), loadSavedSource()]);
  state.cachedManifest = manifest;
  state.savedSource = saved;
  syncResumeBanner();
  await refreshCacheQuotaBadge();

  if (state.cachedManifest) {
    if (state.cachePrefs.autoLaunchCached && (await mountFromOpfsCache(state.cachedManifest))) {
      return;
    }
    if (state.cachedManifest) return;
  }

  if (state.savedSource && state.cachePrefs.autoLaunchCached) {
    const granted = await hasGrantedReadPermission(state.savedSource.handles);
    if (granted) {
      try {
        await mountHandles(state.savedSource.handles, state.savedSource.name);
      } catch (err) {
        logLine(`Auto-resume from saved handle failed: ${errorMessage(err)}`);
      }
    }
  }
}

async function applySourcesToml(text: string): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host) return;
  const cfg = parseAndValidateSourcesToml(text);
  state.config = cfg;
  await selectGraphicsBackend(cfg.runtime.renderer);
  logLine(`Loaded sources.toml (schema ${cfg.schema}, renderer=${cfg.runtime.renderer}).`);
  const discTarget = cfg.disc.url || cfg.disc.manifest;
  if (discTarget) {
    const mount = await fetchDiscSourceFromUrl({
      url: discTarget,
      format: cfg.disc.url ? cfg.disc.format : "manifest",
      sha256: cfg.disc.sha256 ?? "",
      entryCue: cfg.disc.entry_cue ?? "",
      extractorWasmUrl: cfg.disc.extractor_wasm_url ?? "",
      cacheMode: cfg.disc.cache,
      fs: state.host.FS,
      mountRoot: "/disc",
      onProgress: (label, loaded, total) => setProgress(label, loaded, total),
    });
    mountResolvedDisc(mount);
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
    ensureUserDir(state.host);
    state.host.FS.writeFile(`/user/${cat.id}.toml`, res.bytes);
    recordMountedSource(`catalog: ${cat.id}`);
  }
  clearProgress();
}

async function loadSourceFromUrl(rawUrl: string): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host) return;
  const trimmed = rawUrl.trim();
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
        cacheMode: state.config?.disc?.cache ?? "indexeddb",
        onProgress: (loaded, total) => setProgress("mod", loaded, total),
      });
      writeAndMountBytes(lower.slice(lower.lastIndexOf("/") + 1) || "mod.pk4", res.bytes);
      return;
    }
    const mount = await fetchDiscSourceFromUrl({
      url: trimmed,
      format: state.config?.disc?.format ?? "auto",
      entryCue: state.config?.disc?.entry_cue ?? "",
      extractorWasmUrl: state.config?.disc?.extractor_wasm_url ?? "",
      cacheMode: state.config?.disc?.cache ?? "indexeddb",
      fs: state.host.FS,
      mountRoot: "/disc",
      onProgress: (label, loaded, total) => setProgress(label, loaded, total),
    });
    mountResolvedDisc(mount);
  } catch (err) {
    logLine(`URL load failed (${trimmed}): ${errorMessage(err)}`);
  } finally {
    clearProgress();
  }
}

async function importUserSaves(fileList: FileList | null): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host || !fileList?.length) return;
  for (const file of Array.from(fileList)) {
    try {
      const data = new Uint8Array(await file.arrayBuffer());
      const target = importSaveFile(state.host.FS, file.name, data);
      logLine(`Imported save ${target} (${data.byteLength} bytes)`);
    } catch (err) {
      logLine(`Save import failed (${file.name}): ${errorMessage(err)}`);
    }
  }
  await syncSaves();
}

function downloadSaves(): void {
  if (!state.host) return;
  const bundle = exportSaveFiles(state.host.FS);
  const names = Object.keys(bundle);
  if (!names.length) {
    showToast("No save files in /saves yet");
    return;
  }
  const blob = new Blob([JSON.stringify(bundle)], { type: "application/json" });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "openbof-saves.json";
  link.click();
  URL.revokeObjectURL(link.href);
  logLine(`Exported ${names.length} save file(s).`);
}

const DEFAULT_WEB_GAME_ID = "bof3.modern";
let saveShareQrPages: string[] = [];
let saveShareQrIndex = 0;

function renderSaveShareQrPage(): void {
  const panel = el("save-share-qr-panel");
  const prevBtn = el<HTMLButtonElement>("btn-save-qr-prev");
  const nextBtn = el<HTMLButtonElement>("btn-save-qr-next");
  const caption = el("save-share-qr-caption");
  if (!state.host || !saveShareQrPages.length) {
    panel.hidden = true;
    return;
  }
  const idx = Math.max(0, Math.min(saveShareQrPages.length - 1, saveShareQrIndex));
  saveShareQrIndex = idx;
  const payload = saveShareQrPages[idx] ?? "";
  let qrReply: QrMatrixReply;
  try {
    qrReply = JSON.parse(state.host.encodeQrMatrix(payload)) as QrMatrixReply;
  } catch {
    panel.hidden = true;
    return;
  }
  const canvas = el<HTMLCanvasElement>("save-share-qr");
  panel.hidden = !renderQrMatrixToCanvas(canvas, qrReply, 2);
  const total = saveShareQrPages.length;
  prevBtn.disabled = total <= 1 || idx <= 0;
  nextBtn.disabled = total <= 1 || idx + 1 >= total;
  caption.textContent = total <= 1 ? `1 QR (${payload.length} chars)` : `QR ${idx + 1} / ${total}`;
}

function readSaveShareSelection(): { scope: string; cardIndex: number; slot1Based: number } {
  const scope = el<HTMLSelectElement>("save-share-scope").value || "card";
  const cardIndex = Math.max(0, Math.min(1, Number.parseInt(el<HTMLSelectElement>("save-share-card").value, 10) || 0));
  const slot1Based = Math.max(
    0,
    Math.min(15, Number.parseInt(el<HTMLSelectElement>("save-share-slot").value, 10) || 0),
  );
  return { scope, cardIndex, slot1Based };
}

async function handleSaveShareExport(): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host) return;
  const { scope, cardIndex, slot1Based } = readSaveShareSelection();
  const rawReply = state.host.exportSaveShare(scope, cardIndex, slot1Based, DEFAULT_WEB_GAME_ID);
  let reply: SaveShareExportReply;
  try {
    reply = JSON.parse(rawReply) as SaveShareExportReply;
  } catch {
    showToast("Save export returned an invalid response");
    return;
  }
  if (!reply.ok || !reply.share_string) {
    const err = reply.error ?? "Save export failed";
    showToast(err);
    logLine(`Save share export failed: ${err}`);
    return;
  }

  const input = el<HTMLInputElement>("save-share-input");
  input.value = reply.share_string;
  saveShareQrPages = Array.isArray(reply.qr_pages) && reply.qr_pages.length ? reply.qr_pages : [reply.share_string];
  saveShareQrIndex = 0;
  renderSaveShareQrPage();
  const copied = await copyTextToClipboard(reply.share_string);
  const chars = reply.chars ?? reply.share_string.length;
  const pages = saveShareQrPages.length;
  const msg = copied
    ? `Copied ${reply.kind ?? scope} string (${chars} chars, ${pages} QR)`
    : `Exported ${reply.kind ?? scope} string (${chars} chars, ${pages} QR)`;
  showToast(msg);
  logLine(msg);
}

async function handleSaveShareImport(): Promise<void> {
  if (!(await waitForRuntimeReady()) || !state.host) return;
  const input = el<HTMLInputElement>("save-share-input");
  let payload = input.value.trim();
  if (!payload) {
    payload = (await readTextFromClipboard())?.trim() ?? "";
    if (payload) input.value = payload;
  }
  if (!payload) {
    showToast("Paste a BOF3S1: string or BOF3P1: QR chunk first");
    return;
  }

  const { cardIndex, slot1Based } = readSaveShareSelection();
  const rawReply = state.host.importSaveShare(payload, cardIndex, slot1Based, DEFAULT_WEB_GAME_ID);
  let reply: SaveShareImportReply;
  try {
    reply = JSON.parse(rawReply) as SaveShareImportReply;
  } catch {
    showToast("Save import returned an invalid response");
    return;
  }
  if (!reply.ok) {
    const err = reply.error ?? "Save import failed";
    showToast(err);
    logLine(`Save share import failed: ${err}`);
    return;
  }
  if (reply.pending) {
    const msg = `QR chunk received (${reply.qr_received ?? 0}/${reply.qr_total ?? 0})`;
    showToast(msg);
    logLine(msg);
    return;
  }
  await syncSaves();
  const summary = `Imported ${reply.kind ?? "save"} (${reply.raw_bytes ?? 0} bytes)`;
  showToast(summary);
  logLine(summary);
}

let keyPreset: KeyPreset = "modern";
let swapFace = false;

function wireInputPreferences(): void {
  const layout = el<HTMLSelectElement>("key-preset");
  const swap = el<HTMLInputElement>("swap-face");
  const storageKey = "openbof.controls.v1";
  try {
    const saved = JSON.parse(localStorage.getItem(storageKey) ?? "null");
    if (saved?.preset === "classic") keyPreset = "classic";
    swapFace = saved?.swap === true;
  } catch {
    // Embedded or private contexts may disable persistent storage.
  }
  layout.value = keyPreset;
  swap.checked = swapFace;
  const update = (): void => {
    keyPreset = layout.value === "classic" ? "classic" : "modern";
    swapFace = swap.checked;
    populateKeymapModal();
    try {
      localStorage.setItem(storageKey, JSON.stringify({ preset: keyPreset, swap: swapFace }));
    } catch {
      showToast("Controls changed for this session.");
    }
  };
  layout.addEventListener("change", update);
  swap.addEventListener("change", update);
  populateKeymapModal();
}

function populateKeymapModal(): void {
  const grid = el("keymap-grid");
  grid.replaceChildren();
  state.keyboard?.setPreset(keyPreset);
  for (const binding of state.keyboard?.bindings ?? []) {
    const row = document.createElement("div");
    row.className = "keymap-row";
    const label = document.createElement("span");
    label.textContent = binding.label;
    const kbd = document.createElement("kbd");
    kbd.textContent = binding.keys;
    row.append(label, kbd);
    grid.appendChild(row);
  }
}

function refreshGamepadStatus(): void {
  const pads = typeof navigator.getGamepads === "function" ? navigator.getGamepads() : [];
  setText("gamepad-status", describeGamepads(pads));
}

function openControls(guide: boolean, trigger: HTMLElement): void {
  if (live) setRunning(false);
  el<HTMLDetailsElement>("pocket-guide").open = guide;
  state.controlsModal?.open(trigger);
  el("pocket-guide").parentElement?.scrollTo(0, 0);
}

function wireModals(): void {
  state.resetModal = createModal(el("reset-modal"), {
    initialFocus: el("btn-reset-cancel"),
    onOpen: syncPadVisibility,
    onClose: syncPadVisibility,
  });
  state.controlsModal = createModal(el("controls-modal"), {
    initialFocus: el("btn-controls-close"),
    onOpen() {
      refreshGamepadStatus();
      syncPadVisibility();
    },
    onClose: syncPadVisibility,
  });
  el("btn-reset").addEventListener("click", () => {
    if (live) setRunning(false);
    state.resetModal?.open(el("btn-reset"));
  });
  el("btn-reset-close").addEventListener("click", () => state.resetModal?.close());
  el("btn-reset-cancel").addEventListener("click", () => state.resetModal?.close());
  el("btn-reset-confirm").addEventListener("click", () => {
    state.resetModal?.close();
    state.audio?.reset();
    if (live) return controlPlayer(live, "reset");
    const ok = state.host?.reset() ?? false;
    refreshFrame();
    logLine(ok ? "Session reset complete." : "Reset export unavailable.");
    showToast(ok ? "Session reset" : "Reset unavailable");
  });
  el("btn-controls").addEventListener("click", () => openControls(false, el("btn-controls")));
  el("btn-controls-close").addEventListener("click", () => state.controlsModal?.close());
}

function wireTransportControls(): void {
  const toggleRun = (): void => setRunning(!state.running);
  el("btn-run").addEventListener("click", toggleRun);
  el("m-btn-run").addEventListener("click", toggleRun);
  el("btn-step").addEventListener("click", () => {
    if (live) {
      if (!state.running && !live.busy && live.status) advancePlayer(live, 1, 0);
      return;
    }
    state.host?.stepTicks(1);
    refreshFrame();
  });
  for (const btn of document.querySelectorAll<HTMLButtonElement>("[data-turbo]")) {
    btn.addEventListener("click", () => setTurbo(normalizeTurbo(btn.dataset.turbo)));
  }
  el("m-btn-turbo").addEventListener("click", cycleTurbo);
  el("btn-mute").addEventListener("click", toggleMute);
  el("m-btn-mute").addEventListener("click", toggleMute);
  el("btn-bar-reveal").addEventListener("click", () => setBarRevealed(true));
  el("btn-fullscreen").addEventListener("click", () => {
    if (document.fullscreenElement) void document.exitFullscreen();
    else void document.documentElement.requestFullscreen?.();
  });
  const toggleDrawer = (): void => setDrawerOpen(!document.body.classList.contains("drawer-open"));
  el("btn-drawer").addEventListener("click", toggleDrawer);
  el("m-btn-drawer").addEventListener("click", toggleDrawer);
  el("btn-drawer-close").addEventListener("click", () => setDrawerOpen(false));
  el("hero-dismiss").addEventListener("click", enterTheaterMode);
}

function wireSaveControls(): void {
  for (const id of ["btn-quick-save", "drawer-btn-quick-save", "m-btn-quick-save"]) {
    el(id).addEventListener("click", saveQuickSlot);
  }
  for (const id of ["btn-quick-load", "drawer-btn-quick-load"]) {
    el(id).addEventListener("click", loadQuickSlot);
  }
  el("btn-sync").addEventListener("click", syncSaves);
  el("btn-export").addEventListener("click", downloadSaves);
  el("btn-save-share-copy").addEventListener("click", () => void handleSaveShareExport());
  el("btn-save-share-import").addEventListener("click", () => void handleSaveShareImport());
  el("btn-save-qr-prev").addEventListener("click", () => {
    saveShareQrIndex = Math.max(0, saveShareQrIndex - 1);
    renderSaveShareQrPage();
  });
  el("btn-save-qr-next").addEventListener("click", () => {
    saveShareQrIndex = Math.min(saveShareQrPages.length - 1, saveShareQrIndex + 1);
    renderSaveShareQrPage();
  });
  const input = el<HTMLInputElement>("save-input");
  input.addEventListener("change", () => void importUserSaves(input.files));
}

function wireDisplayControls(): void {
  el("btn-screenshot").addEventListener("click", capturePngScreenshot);
  el("drawer-btn-screenshot").addEventListener("click", capturePngScreenshot);
  for (const id of ["preset-select", "aspect-select", "backend-select", "display-effects"]) {
    el(id).addEventListener("change", () => void applyDisplaySettings(id === "backend-select"));
  }
}

function wireSourceControls(): void {
  const onSelectFiles = (): void => void pickWithHandleStore("files", "file-input");
  const onSelectFolder = (): void => void pickWithHandleStore("directory", "folder-input");
  el("hero-select-files").addEventListener("click", onSelectFiles);
  el("btn-select-files").addEventListener("click", onSelectFiles);
  el("hero-select-folder").addEventListener("click", onSelectFolder);
  el("btn-select-folder").addEventListener("click", onSelectFolder);
  el<HTMLInputElement>("file-input").addEventListener("change", (ev) => {
    const input = ev.target as HTMLInputElement;
    void mountUserFiles(input.files);
    input.value = "";
  });
  el<HTMLInputElement>("folder-input").addEventListener("change", (ev) => {
    void mountUserFiles((ev.target as HTMLInputElement | null)?.files ?? null);
  });
  el("btn-resume-source").addEventListener("click", () => void resumeSavedSource());
  el("btn-change-disc").addEventListener("click", openChangeDiscOverlay);
  el("drawer-btn-change-disc").addEventListener("click", openChangeDiscOverlay);
  el("btn-forget-source").addEventListener("click", () => void forgetAllCachedDiscs());
  el("drawer-btn-forget-cache").addEventListener("click", () => void forgetAllCachedDiscs());
  for (const id of ["chk-remember-disc", "drawer-chk-remember-disc"]) {
    el<HTMLInputElement>(id).addEventListener("change", (ev) => {
      updateCachePrefs({ rememberDisc: Boolean((ev.target as HTMLInputElement | null)?.checked) });
    });
  }
  for (const id of ["chk-auto-launch", "drawer-chk-auto-launch"]) {
    el<HTMLInputElement>(id).addEventListener("change", (ev) => {
      updateCachePrefs({ autoLaunchCached: Boolean((ev.target as HTMLInputElement | null)?.checked) });
    });
  }
  el<HTMLFormElement>("url-form").addEventListener("submit", (ev) => {
    ev.preventDefault();
    void loadSourceFromUrl(el<HTMLInputElement>("source-url").value);
  });
  const dropZone = el("drop-zone");
  dropZone.addEventListener("dragover", (ev) => {
    ev.preventDefault();
    dropZone.classList.add("drag-over");
  });
  dropZone.addEventListener("dragleave", () => dropZone.classList.remove("drag-over"));
  dropZone.addEventListener("drop", async (ev) => {
    ev.preventDefault();
    dropZone.classList.remove("drag-over");
    try {
      if (live) return showToast("Use Change disc before loading a new source.");
      const track = dataTrack(Array.from(ev.dataTransfer?.files ?? []));
      if (track) return openPlayer(track);
      await mountUserEntries(await collectEntriesFromDataTransfer(ev.dataTransfer));
    } catch (err) {
      logLine(`Drop load failed: ${errorMessage(err)}`);
      showToast(errorMessage(err));
    }
  });
}

const WEB_BUTTONS: Readonly<Record<string, string>> = {
  Period: "btn-step",
  Pause: "btn-run",
  F5: "btn-quick-save",
  F9: "btn-quick-load",
  F10: "btn-drawer",
  F11: "btn-fullscreen",
  F12: "btn-screenshot",
};

function handlePlayerShortcut(event: KeyboardEvent): void {
  if (event.metaKey) return;
  if (event.ctrlKey || event.altKey) {
    if (event.ctrlKey && !event.altKey && event.code === "KeyR" && event.target === el("canvas")) {
      event.preventDefault();
      el("btn-reset").click();
    }
    if (event.altKey && !event.ctrlKey && event.code === "Enter") {
      event.preventDefault();
      el("btn-fullscreen").click();
    }
    return;
  }
  const key = event.key === "?" ? "F1" : event.code;
  const button = key === "KeyP" && keyPreset === "modern" ? "btn-run" : WEB_BUTTONS[key];
  if (key === "F1" || key === "F6") {
    event.preventDefault();
    openControls(key === "F6", el("canvas"));
  } else if (key === "F8") {
    event.preventDefault();
    setDrawerOpen(true);
    el("runtime-status").scrollIntoView({ block: "nearest" });
  } else if (key === "Tab" && state.running && event.target === el("canvas")) {
    event.preventDefault();
    if (event.shiftKey) cycleTurbo();
    else setTurbo(state.turbo === 1 ? 2 : 1);
  } else if (button) {
    event.preventDefault();
    if (live && (key === "F5" || key === "F9")) showToast("Saves are disabled during local disc play.");
    else el(button).click();
  } else if (key === "F2" || key === "F3") {
    event.preventDefault();
    const slot = el<HTMLSelectElement>("quick-slot");
    slot.selectedIndex = (selectedSlot() + (key === "F2" ? -1 : 1) + slot.length) % slot.length;
    showToast("Slot " + (selectedSlot() + 1));
  }
}

function inputModalOpen(): boolean {
  return Boolean(state.resetModal?.isOpen() || state.controlsModal?.isOpen());
}

function wirePlayerInput(embedded: boolean): void {
  window.addEventListener("blur", () => { if (live) setRunning(false); });
  document.addEventListener("visibilitychange", () => { if (live && document.hidden) setRunning(false); });
  window.addEventListener("keydown", (ev) => {
    if (ev.defaultPrevented || ev.repeat || inputModalOpen()) return;
    if (ev.code === "Escape" && (live || !embedded)) {
      ev.preventDefault();
      if (!embedded || state.running) setRunning(!state.running);
    }
  });
  state.keyboard = new KeyboardInput(
    window,
    () => inputModalOpen() || (embedded && (!live?.studio || !state.running || !document.hasFocus())),
    embedded ? undefined : handlePlayerShortcut,
  );
}

function wireInputAndLogControls(): void {
  wirePlayerInput(false);
  wireInputPreferences();
  state.touchPad = createTouchPad(el("touch-pad"));
  const toggles = [el("btn-touch-pad"), el("m-btn-touch-pad")];
  const setPadEnabled = (enabled: boolean): void => {
    padEnabled = enabled;
    for (const button of toggles) {
      button.classList.toggle("active", enabled);
      button.setAttribute("aria-pressed", String(enabled));
    }
    syncPadVisibility();
  };
  const coarsePointer = matchMedia("(pointer: coarse)").matches;
  if (coarsePointer) setDrawerOpen(false);
  setPadEnabled(coarsePointer);
  for (const button of toggles) button.addEventListener("click", () => setPadEnabled(!padEnabled));
  window.addEventListener("gamepadconnected", (ev) => {
    refreshGamepadStatus();
    showToast(`Gamepad connected: ${ev.gamepad.id}`);
  });
  window.addEventListener("gamepaddisconnected", (ev) => {
    refreshGamepadStatus();
    showToast(`Gamepad disconnected: ${ev.gamepad.id}`);
  });
  el("btn-log-copy").addEventListener("click", () => {
    void navigator.clipboard?.writeText(el("log").textContent ?? "");
    showToast("Runtime log copied");
  });
  el("btn-log-clear").addEventListener("click", () => {
    el("log").textContent = "";
  });
}

function wireDevConsole(): void {
  state.devConsole = createDevConsole(
    {
      form: el<HTMLFormElement>("dev-form"),
      input: el<HTMLInputElement>("dev-input"),
      output: el<HTMLPreElement>("dev-output"),
      quickBar: el("dev-quick-bar"),
      clearBtn: el<HTMLButtonElement>("btn-dev-clear"),
      refreshHelpBtn: el<HTMLButtonElement>("btn-dev-help"),
    },
    (cmd) => state.host?.execDevCommand(cmd) ?? '{"ok":false,"error":"not ready"}',
    refreshFrame,
  );
  state.devConsole.loadQuickCommands();
}

type Player = ReturnType<typeof openDiscPreview> & {
  studio?: {
    report: (state: Record<string, unknown>) => void;
    pending?: { requestId?: string };
  };
  status?: WebRuntimeStatus;
  busy: boolean;
  serial: number;
  hz: number;
  previous: number;
  credit: number;
  blocked: number;
  guide: boolean;
};

let live: Player | undefined;
let playerSampleRate = 48000;

function controlPlayer(player: Player, action: "reset" | "pause"): void {
  if (!player.status) return;
  player.busy = true;
  player.worker.postMessage({ action, serial: ++player.serial });
}

function advancePlayer(player: Player, ticks: number, mask: number): void {
  player.busy = true;
  player.worker.postMessage({
    action: "advance", ticks, mask, serial: ++player.serial,
    sampleRate: playerSampleRate, mute: Boolean(player.studio) || state.muted || !state.running || state.turbo !== 1,
  });
}

function pollPlayer(player: Player, now: number): void {
  if (player.studio && (!state.running || !document.hasFocus() || document.hidden)) {
    setRunning(false);
    return;
  }
  const pads = navigator.getGamepads?.() ?? [];
  const shortcut = playerShortcut(pads, Boolean(player.studio));
  if (shortcut && !player.guide && document.hasFocus() && !inputModalOpen()) {
    if (shortcut === "menu") setRunning(!state.running);
    else openControls(shortcut === "guide", el("canvas"));
  }
  player.guide = Boolean(shortcut);
  if (!state.running) return;
  // Keep one packet in flight and never replay a long stall's worth of old input.
  const elapsed = Math.max(0, now - player.previous);
  player.previous = now;
  player.credit = Math.min(2, player.credit + elapsed * player.hz / 1000);
  if (player.busy || player.credit < 1) return;
  const ticks = Math.floor(player.credit);
  player.credit -= ticks;
  const input = combinedInputMask(pads);
  player.blocked &= input;
  const held = input & ~player.blocked;
  advancePlayer(player, ticks * (held & INPUT_BITS.l3 ? Math.max(2, state.turbo) : state.turbo), held);
}

function setPlayerControls(active: boolean): void {
  // The main module's saves, packs and developer commands belong to a different world.
  for (const id of [
    "btn-quick-save", "btn-quick-load", "drawer-btn-quick-save", "drawer-btn-quick-load", "m-btn-quick-save",
    "btn-sync", "btn-export", "btn-save-share-copy", "btn-save-share-import",
    "save-input", "btn-load-url", "backend-select",
    "btn-select-files", "btn-select-folder",
  ]) el<HTMLButtonElement>(id).disabled = active;
  el("dev-console-card").toggleAttribute("inert", active);
}

function closePlayer(): void {
  if (!live) return;
  const player = live;
  live = undefined;
  cancelAnimationFrame(state.rafId);
  player.worker.terminate();
  state.running = false;
  syncPadVisibility();
  state.keyboard?.releaseAll();
  state.audio?.setPaused(true);
  state.audio?.reset();
  syncRunButtons();
  if (!player.studio) {
    setPlayerControls(false);
    showToast("Data track unloaded");
  }
  setText("pill-disc", `Mounted: ${state.mountedSources.length}`);
  player.restore();
}

function openPlayer(image: File): void {
  const choice = el<HTMLSelectElement>("backend-select").value;
  mountPlayer(image, choice === "auto" ? state.backend.backend : choice);
}

function reportPlayer(player: Player, error?: string, requestId?: string): void {
  const studio = player.studio;
  if (!studio) return;
  const status = player.status;
  if (!error) {
    requestId = studio.pending?.requestId;
    studio.pending = undefined;
  }
  studio.report({
    ok: !error, requestId, error, running: state.running,
    phase: status?.phase, ticks: status?.ticks, backend: status?.webgpu_active ? "webgpu" : "webgl2",
  });
}

function controlError(player: Player, action: string): string | undefined {
  if (player.studio?.pending) return "Player control in progress";
  if (action === "play" && document.hidden) return "Player is hidden";
  if (action === "step" && (state.running || player.busy)) return "Pause before stepping";
  if (!["play", "pause", "step", "stop", "reset"].includes(action)) return "Unknown player control";
  return undefined;
}

function studioControl(player: Player, action: string, requestId?: string): void {
  const studio = player.studio;
  if (!studio || player !== live) return;
  const error = controlError(player, action);
  if (error) return reportPlayer(player, error, requestId);
  studio.pending = { requestId };
  if (action === "step") return advancePlayer(player, 1, 0);
  if (action === "reset" || action === "stop") {
    setRunning(false);
    return controlPlayer(player, "reset");
  }
  if (state.running === (action === "play")) {
    if (!player.busy || state.running) reportPlayer(player);
    return;
  }
  setRunning(action === "play");
}

const openStudioPlayer: NonNullable<EmbedBridgeOptions["openLive"]> = (image, backend, report) => {
  const player = mountPlayer(image, backend, { report });
  return {
    control: (action, requestId) => studioControl(player, action, requestId),
    dispose: () => { if (player === live) closePlayer(); },
  };
};

function playerReady(player: Player, status: WebRuntimeStatus, image: Blob): void {
  player.hz = status.tick_hz || 60;
  enterTheaterMode();
  if (!player.studio) {
    if (image instanceof File) setText("pill-disc", image.name);
    setBarRevealed(true);
    el("canvas").focus();
    showToast("Disc ready. Choose Start or press Escape. Saves are disabled.");
  }
  state.rafId = requestAnimationFrame(loopFrame);
}

function mountPlayer(image: Blob, backend: string, studio?: Player["studio"]): Player {
  closePlayer();
  const player: Player = {
    ...openDiscPreview(), studio, busy: true, serial: 0, hz: 60,
    previous: 0, credit: 0, blocked: 0, guide: false,
  };
  live = player;
  if (!studio) setPlayerControls(true);
  state.keyboard?.releaseAll();
  const fail = (message: string): void => {
    if (live !== player) return;
    if (studio) {
      studio.report({ ok: false, error: message, terminated: true, running: false, requestId: studio.pending?.requestId });
      return;
    }
    openChangeDiscOverlay();
    logLine(message);
    showToast(message);
  };
  player.worker.onerror = () => fail("Local player stopped. Reopen the data track.");
  player.worker.onmessage = ({ data }) => {
    if (live !== player) return;
    if (!data.ok) return fail(data.error);
    if ((data.serial ?? 0) !== player.serial) return;
    player.busy = false;
    const status: WebRuntimeStatus = data.status;
    if (!player.status) playerReady(player, status, image);
    if (!studio && state.running && !state.muted && data.pcm) state.audio?.pumpPcm(() => data.pcm);
    player.status = status;
    updateHud();
    if (data.display && !studio) showDisplayResult(data.display);
    if (!state.running) reportPlayer(player);
  };
  try {
    const settings = studio ? undefined : displayOptions();
    player.worker.postMessage({ image, canvas: player.canvas, live: true, backend, settings }, [player.canvas]);
  } catch (error) {
    closePlayer();
    throw error;
  }
  return player;
}

function openDiscPreview() {
  setRunning(false);
  state.audio?.reset();
  const original = el<HTMLCanvasElement>("canvas");
  const surface = original.cloneNode(false) as HTMLCanvasElement;
  const canvas = surface.transferControlToOffscreen();
  const worker = new Worker(new URL("./disc_worker.js", import.meta.url));
  original.replaceWith(surface);
  return {
    worker,
    canvas,
    restore() {
      surface.replaceWith(original);
      refreshFrame();
    },
  };
}

function handleEmbedAction(action: string, reply: Record<string, unknown>): void {
  if (action === "preview") {
    if (live?.studio) return;
    setRunning(false);
    state.audio?.reset();
    if (reply.ok !== true) return;
    enterTheaterMode();
    if (reply.discImage) {
      setText("telemetry-pill", `${reply.phase} | ${reply.ticks}t`);
      return;
    }
    refreshFrame();
    if (reply.paused === false) setRunning(true);
  } else if (action === "play-slice" || action === "load-state") {
    setRunning(true);
  } else if (action === "apply-settings" || action === "stage-scene") {
    refreshFrame();
  } else if (action === "unload-state") {
    setRunning(false);
    refreshFrame();
  }
}

async function applyQuerySources(): Promise<boolean> {
  try {
    const query = parseSourceQueryParams(window.location.search);
    const urlInput = el<HTMLInputElement>("source-url");
    if (query.sourcesUrl) {
      urlInput.value = query.sourcesUrl;
      await loadSourceFromUrl(query.sourcesUrl);
      return true;
    }
    if (query.sourceUrl) {
      urlInput.value = query.sourceUrl;
      await loadSourceFromUrl(query.sourceUrl);
      return true;
    }
    return false;
  } catch (err) {
    logLine(`Invalid query parameter: ${errorMessage(err)}`);
    return false;
  }
}

async function initEngine(): Promise<void> {
  glCanvas = el<HTMLCanvasElement>("canvas");
  const factory = resolveEngineFactory(window);
  const rawMod = await factory({ canvas: glCanvas });
  state.host = bindWasmModule(rawMod);
  state.host.init(glCanvas.width, glCanvas.height);
  await selectGraphicsBackend("auto");
  state.audio?.destroy();
  state.audio = createWebAudioWorkletController({
    sampleRate: state.host.pcmSampleRate(),
    onSampleRateReady: (hz) => {
      playerSampleRate = hz;
      state.host?.setOutputSampleRate(hz);
    },
  });
  const initialStatus = readStatus();
  state.runtimeGate = createRuntimeReadyGate({
    runtimeInit: Promise.resolve(),
    fs: state.host.FS,
    idbfsMounted: Boolean(initialStatus?.idbfs_mounted),
    idbfsReady: rawMod.__idbfsReady ?? null,
  });
  await state.runtimeGate.waitForReady();
  refreshFrame();
}

async function boot(): Promise<void> {
  const embed = isEmbedMode(window.location.search);
  if (embed) document.body.classList.add("embed-studio");

  await initEngine();
  setText("badge", "Ready");
  for (const id of ENABLE_ON_BOOT_IDS) el<HTMLButtonElement>(id).disabled = false;
  logLine(`OpenBOF WASM initialized (backend=${state.backend.backend}, reason=${state.backend.reason}).`);

  if (embed && state.host) {
    const host = state.host;
    wirePlayerInput(true);
    const supported = typeof Worker === "function" && typeof HTMLCanvasElement.prototype.transferControlToOffscreen === "function";
    installEmbedBridge(window, {
      dispatch: (json) => host.dispatchEmbed(json),
      openDisc: supported ? openDiscPreview : undefined,
      openLive: supported ? openStudioPlayer : undefined,
      onAction: handleEmbedAction,
    });
  } else {
    state.cachePrefs = loadDiscCachePreferences();
    syncCachePrefsUi();
    wireModals();
    wireTransportControls();
    restoreDisplayPreferences();
    wireSaveControls();
    wireDisplayControls();
    wireSourceControls();
    wireInputAndLogControls();
    wireDevConsole();
    const overriddenByQuery = await applyQuerySources();
    if (overriddenByQuery) {
      await refreshCacheQuotaBadge();
    } else {
      await runAutoResumeStartup();
    }
  }

  window.addEventListener("beforeunload", () => {
    closePlayer();
    state.audio?.destroy();
    state.backend.presenter?.destroy();
    if (state.host) {
      void state.host.syncSaves();
      state.host.shutdown();
    }
  });
}

if (typeof document !== "undefined") {
  boot().catch((err: unknown) => {
    setText("badge", "Error");
    logLine(`Boot failed: ${errorMessage(err)}`);
  });
}
