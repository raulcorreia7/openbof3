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
import { installEmbedBridge, isEmbedMode } from "./embed.ts";
import {
  entriesFromHandles,
  forgetSavedSource,
  hasGrantedReadPermission,
  loadSavedSource,
  pickerSupport,
  pickSourceHandles,
  saveSourceHandles,
  type SavedSource,
} from "./handle_store.ts";
import {
  createKeyboardInput,
  describeGamepads,
  KEY_BINDINGS,
  normalizeTurbo,
  pollGamepadMask,
  TURBO_FACTORS,
  type KeyboardInput,
  type TurboFactor,
} from "./input.ts";
import { createModal, type ModalController } from "./modal.ts";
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
  "drawer-btn-quick-save",
  "drawer-btn-quick-load",
  "drawer-btn-screenshot",
  "m-btn-run",
  "m-btn-quick-save",
] as const;

const ASPECT_CLASSES = ["aspect-16-9", "aspect-4-3", "aspect-16-10", "aspect-auto"] as const;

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
  if (!state.host) return null;
  try {
    return JSON.parse(state.host.statusJson()) as WebRuntimeStatus;
  } catch {
    return null;
  }
}

function formatBackendLabel(st: WebRuntimeStatus): string {
  if (st.webgpu_active || state.backend.backend === "webgpu") {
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
  const host = state.host;
  if (!host) return;
  const presenter = state.backend.presenter;
  if (presenter) host.renderToWebGpu(presenter);
  updateHud();
}

function combinedInputMask(): number {
  const keyMask = state.keyboard?.mask() ?? 0;
  const touchMask = state.touchPad?.mask() ?? 0;
  const pads = typeof navigator.getGamepads === "function" ? navigator.getGamepads() : [];
  return keyMask | touchMask | pollGamepadMask(pads);
}

function loopFrame(): void {
  if (!state.running || !state.host) return;
  state.host.pushInput(combinedInputMask());
  state.host.stepTicks(state.turbo);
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

function startLoop(): void {
  if (state.running || !state.host) return;
  state.running = true;
  state.host.setPaused(false);
  void state.audio?.start();
  state.audio?.setPaused(false);
  syncRunButtons();
  enterTheaterMode();
  el<HTMLCanvasElement>("canvas").focus();
  state.rafId = window.requestAnimationFrame(loopFrame);
}

function stopLoop(): void {
  if (!state.running) return;
  state.running = false;
  state.host?.setPaused(true);
  state.audio?.setPaused(true);
  window.cancelAnimationFrame(state.rafId);
  syncRunButtons();
}

function setDrawerOpen(open: boolean): void {
  document.body.classList.toggle("drawer-open", open);
  el("drawer").toggleAttribute("inert", !open);
  el("btn-drawer").setAttribute("aria-expanded", String(open));
  el("m-btn-drawer").classList.toggle("active", open);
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

function runQuickSlot(mode: "save" | "load"): void {
  if (!state.host) return;
  const slot = selectedSlot();
  const ok = mode === "save" ? state.host.quickSave(slot) : state.host.quickLoad(slot);
  if (ok && mode === "save") state.host.syncSaves();
  if (ok && mode === "load") refreshFrame();
  const msg =
    mode === "save"
      ? ok
        ? `Saved slot ${slot + 1}`
        : `Quick save slot ${slot + 1} unavailable`
      : ok
        ? `Loaded slot ${slot + 1}`
        : `Quick load slot ${slot + 1} empty`;
  logLine(msg);
  showToast(msg);
  if (mode === "save") updateHud();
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

function applyAspectClass(aspect: string): void {
  const wrap = el("canvas-wrap");
  wrap.classList.remove(...ASPECT_CLASSES);
  const map: Record<string, string> = {
    "4:3": "aspect-4-3",
    "16:9": "aspect-16-9",
    "16:10": "aspect-16-10",
    auto: "aspect-auto",
  };
  wrap.classList.add(map[aspect] ?? "aspect-16-9");
}

async function selectGraphicsBackend(preferred: RendererKind | "auto"): Promise<void> {
  const canvas = el<HTMLCanvasElement>("canvas");
  const nav = navigator as Navigator & { gpu?: WebGpuInterfaceLike };
  state.backend.presenter?.destroy();
  state.backend = await probeWebGpuBackend({
    preferredRenderer: preferred,
    gpu: nav.gpu ?? null,
    canvas: canvas as unknown as WebGpuCanvasLike,
  });
  state.host?.setBackend(state.backend.backend, state.backend.wgslReady);
  refreshFrame();
  logLine(`Graphics backend: ${state.backend.backend} (${state.backend.reason}).`);
}

async function applyDisplaySettings(): Promise<void> {
  const preset = el<HTMLSelectElement>("preset-select").value;
  const aspect = el<HTMLSelectElement>("aspect-select").value;
  const requested = el<HTMLSelectElement>("backend-select").value as RendererKind | "auto";
  applyAspectClass(aspect);
  await selectGraphicsBackend(requested);
  if (state.host) {
    state.host.dispatchEmbed(
      JSON.stringify({
        type: "embed:apply-settings",
        preset,
        aspect,
        renderer: state.backend.backend,
      }),
    );
  }
  updateHud();
  showToast(`Applied ${preset} / ${aspect} / ${state.backend.backend}`);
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
    startLoop();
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

async function mountUserFiles(fileList: FileList | null): Promise<void> {
  try {
    await mountUserEntries(await collectEntriesFromFiles(fileList));
  } catch (err) {
    logLine(`File load failed: ${errorMessage(err)}`);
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
  stopLoop();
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
    const sourceName = handles.length === 1 ? handles[0]?.name : `${handles.length} disc files`;
    await mountUserEntries(await entriesFromHandles(handles), { sourceName });
  } catch (err) {
    if (!(err instanceof Error) || err.name !== "AbortError") {
      logLine(`Source picker failed: ${errorMessage(err)}`);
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
    const entries = await entriesFromHandles(state.savedSource.handles);
    await mountUserEntries(entries, { sourceName: state.savedSource.name });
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
        const entries = await entriesFromHandles(state.savedSource.handles);
        await mountUserEntries(entries, { sourceName: state.savedSource.name });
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
  state.host.syncSaves();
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

function populateKeymapModal(): void {
  const grid = el("keymap-grid");
  grid.replaceChildren();
  for (const binding of KEY_BINDINGS) {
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

function wireModals(): void {
  populateKeymapModal();
  state.resetModal = createModal(el("reset-modal"), {
    initialFocus: el("btn-reset-cancel"),
  });
  state.controlsModal = createModal(el("controls-modal"), {
    initialFocus: el("btn-controls-close"),
    onOpen: refreshGamepadStatus,
  });
  el("btn-reset").addEventListener("click", () => state.resetModal?.open(el("btn-reset")));
  el("btn-reset-close").addEventListener("click", () => state.resetModal?.close());
  el("btn-reset-cancel").addEventListener("click", () => state.resetModal?.close());
  el("btn-reset-confirm").addEventListener("click", () => {
    state.resetModal?.close();
    state.audio?.reset();
    const ok = state.host?.reset() ?? false;
    refreshFrame();
    logLine(ok ? "Session reset complete." : "Reset export unavailable.");
    showToast(ok ? "Session reset" : "Reset unavailable");
  });
  el("btn-controls").addEventListener("click", () => state.controlsModal?.open(el("btn-controls")));
  el("btn-controls-close").addEventListener("click", () => state.controlsModal?.close());
}

function wireTransportControls(): void {
  const toggleRun = (): void => (state.running ? stopLoop() : startLoop());
  el("btn-run").addEventListener("click", toggleRun);
  el("m-btn-run").addEventListener("click", toggleRun);
  el("btn-step").addEventListener("click", () => {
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

function wireSaveAndDisplayControls(): void {
  const onSave = (): void => runQuickSlot("save");
  const onLoad = (): void => runQuickSlot("load");
  el("btn-quick-save").addEventListener("click", onSave);
  el("drawer-btn-quick-save").addEventListener("click", onSave);
  el("m-btn-quick-save").addEventListener("click", onSave);
  el("btn-quick-load").addEventListener("click", onLoad);
  el("drawer-btn-quick-load").addEventListener("click", onLoad);
  el("btn-screenshot").addEventListener("click", capturePngScreenshot);
  el("drawer-btn-screenshot").addEventListener("click", capturePngScreenshot);
  el("btn-sync").addEventListener("click", () => {
    state.host?.syncSaves();
    logLine("Synced /saves to persistent storage.");
    showToast("Saves synced");
  });
  el("btn-export").addEventListener("click", downloadSaves);
  el<HTMLInputElement>("save-input").addEventListener("change", (ev) => {
    void importUserSaves((ev.target as HTMLInputElement | null)?.files ?? null);
  });
  for (const id of ["preset-select", "aspect-select", "backend-select"]) {
    el(id).addEventListener("change", () => void applyDisplaySettings());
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
    void mountUserFiles((ev.target as HTMLInputElement | null)?.files ?? null);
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
      await mountUserEntries(await collectEntriesFromDataTransfer(ev.dataTransfer));
    } catch (err) {
      logLine(`Drop load failed: ${errorMessage(err)}`);
    }
  });
}

function wireInputAndLogControls(): void {
  state.keyboard = createKeyboardInput(
    window,
    () => Boolean(state.resetModal?.isOpen() || state.controlsModal?.isOpen()),
  );
  state.touchPad = createTouchPad(el("touch-pad"));
  el("btn-touch-pad").addEventListener("click", () => {
    const next = !(state.touchPad?.isVisible() ?? false);
    state.touchPad?.setVisible(next);
    el("btn-touch-pad").classList.toggle("active", next);
    el("btn-touch-pad").setAttribute("aria-pressed", String(next));
  });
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

function handleEmbedAction(action: string): void {
  if (action === "play-slice" || action === "load-state") {
    startLoop();
  } else if (action === "unload-state") {
    stopLoop();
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
  const canvas = el<HTMLCanvasElement>("canvas");
  const factory = resolveEngineFactory(window);
  const nav = navigator as Navigator & { gpu?: WebGpuInterfaceLike };
  state.backend = await probeWebGpuBackend({
    preferredRenderer: "auto",
    gpu: nav.gpu ?? null,
    canvas: canvas as unknown as WebGpuCanvasLike,
  });
  const rawMod = await factory({ canvas: state.backend.backend === "webgpu" ? null : canvas });
  state.host = bindWasmModule(rawMod);
  state.host.init(1280, 720);
  state.host.setBackend(state.backend.backend, state.backend.wgslReady);
  state.audio?.destroy();
  state.audio = createWebAudioWorkletController({
    sampleRate: state.host.pcmSampleRate(),
    onSampleRateReady: (hz) => {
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
    installEmbedBridge(window, {
      dispatch: (json) => host.dispatchEmbed(json),
      onAction: handleEmbedAction,
    });
  } else {
    state.cachePrefs = loadDiscCachePreferences();
    syncCachePrefsUi();
    wireModals();
    wireTransportControls();
    wireSaveAndDisplayControls();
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
    state.audio?.destroy();
    state.backend.presenter?.destroy();
    if (state.host) {
      state.host.syncSaves();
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
