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
  type SaveVFS,
  type SourcesConfig,
} from "./sources_loader.ts";

interface WebRuntimeStatus {
  webgl_active?: boolean;
  driver?: string;
  backend?: string;
  ticks: number;
  packs_mounted: number;
  rewind_frames: number;
  idbfs_mounted?: boolean;
  input_mask?: number;
}

interface EmscriptenWebFS extends ArchiveVFS, SaveVFS {
  analyzePath(path: string): { exists: boolean };
  readFile(path: string): Uint8Array;
}

interface OpenBOFWebModule {
  FS: EmscriptenWebFS;
  UTF8ToString(ptr: number): string;
  ccall(ident: string, returnType: string, argTypes: string[], args: unknown[]): number;
  _openbof_web_init(w: number, h: number): number;
  _openbof_web_status_json(): number;
  _openbof_web_push_input(mask: number): void;
  _openbof_web_step_ticks(ticks: number): void;
  _openbof_web_sync_saves(): void;
  _openbof_web_shutdown(): void;
}

interface DirectoryEntryHandleLike {
  kind: "file" | "directory";
  getFile?: () => Promise<PickedFileLike>;
  entries?: () => AsyncIterable<[string, DirectoryEntryHandleLike]>;
}

interface WindowWithPickers extends Window {
  showDirectoryPicker?: (options?: { mode?: "read" | "readwrite" }) => Promise<DirectoryEntryHandleLike>;
}

declare function createOpenBOF(options?: { canvas?: HTMLCanvasElement | null }): Promise<OpenBOFWebModule>;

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
]);

let Module: OpenBOFWebModule | null = null;
let running = false;
let rafId = 0;
let heldKeys = 0;
let activeConfig: SourcesConfig | null = null;

function requireEl<T extends HTMLElement = HTMLElement>(id: string): T {
  const node = document.getElementById(id);
  if (!node) throw new Error(`Missing DOM element #${id}`);
  return node as T;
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
  if (!Module) return null;
  const ptr = Module._openbof_web_status_json();
  return JSON.parse(Module.UTF8ToString(ptr)) as WebRuntimeStatus;
}

function updateHud(): void {
  const st = readStatus();
  if (!st) return;
  requireEl("stat-backend").textContent = st.webgl_active ? "WebGL2" : st.driver || st.backend || "-";
  requireEl("stat-ticks").textContent = String(st.ticks);
  requireEl("stat-packs").textContent = String(st.packs_mounted);
  requireEl("stat-rewind").textContent = String(st.rewind_frames);
  requireEl("stat-storage").textContent = st.idbfs_mounted ? "IDBFS" : "MEMFS";
  requireEl("stat-input").textContent = `0x${(st.input_mask || 0).toString(16)}`;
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

function loopFrame(): void {
  if (!running || !Module) return;
  const mask = heldKeys | pollGamepadMask();
  Module._openbof_web_push_input(mask);
  Module._openbof_web_step_ticks(1);
  updateHud();
  rafId = requestAnimationFrame(loopFrame);
}

function ensureUserDir(mod: OpenBOFWebModule): void {
  if (!mod.FS.analyzePath("/user").exists) {
    mod.FS.mkdir("/user");
  }
}

function writeAndMountBytes(name: string, bytes: Uint8Array): boolean {
  if (!Module) return false;
  ensureUserDir(Module);
  const safeName = name.replace(/[^a-zA-Z0-9._-]/g, "_");
  const target = `/user/${safeName}`;
  Module.FS.writeFile(target, bytes);
  const ok = Module.ccall("openbof_web_mount_pack_file", "number", ["string"], [target]);
  logLine(ok ? `Mounted ${safeName} (${bytes.byteLength} bytes)` : `Failed to mount ${safeName}`);
  updateHud();
  return ok === 1;
}

function startLoop(): void {
  if (running || !Module) return;
  running = true;
  requireEl("btn-run").textContent = "Pause";
  requireEl<HTMLCanvasElement>("canvas").focus();
  rafId = requestAnimationFrame(loopFrame);
}

function mountResolvedDisc(mount: MountedDiscResult): void {
  if (!Module) return;
  const target = mount.bfsPath || mount.folderPath || mount.cuePath;
  const cacheNote = mount.fromExtractedCache ? ", extracted cache hit" : "";
  const ok = target
    ? Module.ccall("openbof_web_mount_pack_file", "number", ["string"], [target])
    : 0;
  const detail = mount.kind === "folder"
    ? `${mount.fileCount} file(s)`
    : `${mount.tracks.length} track(s)`;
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
  if (!Module || !entries.length) return;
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
          fs: Module.FS,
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
      const { stagedFiles } = stageEntriesToVFS(Module.FS, discEntries, "/disc");
      const mount = resolveDiscMount(Module.FS, stagedFiles, {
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
  if (!Module || !fileList?.length) return;
  for (const file of Array.from(fileList)) {
    try {
      const data = new Uint8Array(await file.arrayBuffer());
      const target = importSaveFile(Module.FS, file.name, data);
      logLine(`Imported save ${target} (${data.byteLength} bytes)`);
    } catch (err) {
      logLine(`Save import failed (${file.name}): ${errorMessage(err)}`);
    }
  }
  Module._openbof_web_sync_saves();
}

function downloadSaves(): void {
  if (!Module) return;
  const bundle = exportSaveFiles(Module.FS);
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

async function applySourcesToml(text: string): Promise<void> {
  if (!Module) return;
  const cfg = parseAndValidateSourcesToml(text);
  activeConfig = cfg;
  updateHud();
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
        fs: Module.FS,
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
    ensureUserDir(Module);
    Module.FS.writeFile(`/user/${cat.id}.toml`, res.bytes);
    logLine(`Loaded catalog ${cat.id} (${res.bytes.byteLength} bytes, cache=${res.fromCache}).`);
  }
  requireEl("progress-wrap").hidden = true;
}

async function loadSourceFromUrl(rawUrl: string): Promise<void> {
  if (!Module) return;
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
      fs: Module.FS,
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
  Module = await createOpenBOF({ canvas });
  Module._openbof_web_init(1280, 720);
  requireEl("badge").textContent = "Ready";
  for (const id of ["btn-run", "btn-step", "btn-sync", "btn-export"]) {
    requireEl<HTMLButtonElement>(id).disabled = false;
  }
  updateHud();
  logLine("OpenBOF WASM initialized.");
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
    if (!Module) return;
    Module._openbof_web_step_ticks(1);
    updateHud();
  });
  requireEl<HTMLButtonElement>("btn-sync").addEventListener("click", () => {
    if (!Module) return;
    Module._openbof_web_sync_saves();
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
    if (Module) {
      Module._openbof_web_sync_saves();
      Module._openbof_web_shutdown();
    }
  });
}

boot().catch((err: unknown) => {
  requireEl("badge").textContent = "Error";
  logLine(`Boot failed: ${String(err)}`);
});
