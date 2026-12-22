import {
  detectArchiveFormat,
  extractAndMountDisc,
  resolveDiscMount,
  sanitizeArchivePath,
} from "./archive_extractor.mjs";
import {
  exportSaveFiles,
  fetchWithProgressAndCache,
  importSaveFile,
  parseAndValidateSourcesToml,
} from "./sources_loader.mjs";

const KEY_BITS = new Map([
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

let Module = null;
let running = false;
let rafId = 0;
let heldKeys = 0;
let activeConfig = null;

const el = (id) => document.getElementById(id);
const logLine = (msg) => {
  const pre = el("log");
  pre.textContent = `${pre.textContent}${msg}\n`.slice(-4000);
  pre.scrollTop = pre.scrollHeight;
};

function setProgress(label, loaded, total) {
  const wrap = el("progress-wrap");
  const bar = el("progress-bar");
  const text = el("progress-label");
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

function readStatus() {
  if (!Module) return null;
  const ptr = Module._openbof_web_status_json();
  return JSON.parse(Module.UTF8ToString(ptr));
}

function updateHud() {
  const st = readStatus();
  if (!st) return;
  el("stat-backend").textContent = st.webgl_active ? "WebGL2" : st.driver || st.backend;
  el("stat-ticks").textContent = String(st.ticks);
  el("stat-packs").textContent = String(st.packs_mounted);
  el("stat-rewind").textContent = String(st.rewind_frames);
  el("stat-storage").textContent = st.idbfs_mounted ? "IDBFS" : "MEMFS";
  el("stat-input").textContent = `0x${(st.input_mask || 0).toString(16)}`;
  if (activeConfig) {
    el("stat-locale").textContent = activeConfig.runtime.locale;
    const flags = [];
    if (activeConfig.runtime.vanilla) flags.push("vanilla");
    if (activeConfig.runtime.dev_mode) flags.push("dev");
    flags.push(`${activeConfig.runtime.threads}t`);
    el("stat-mode").textContent = flags.join(" / ");
  }
}

function pollGamepadMask() {
  const pads = navigator.getGamepads ? navigator.getGamepads() : [];
  let mask = 0;
  for (const pad of pads) {
    if (!pad) continue;
    if (pad.buttons[12]?.pressed || pad.axes[1] < -0.5) mask |= 1 << 0;
    if (pad.buttons[13]?.pressed || pad.axes[1] > 0.5) mask |= 1 << 1;
    if (pad.buttons[14]?.pressed || pad.axes[0] < -0.5) mask |= 1 << 2;
    if (pad.buttons[15]?.pressed || pad.axes[0] > 0.5) mask |= 1 << 3;
    if (pad.buttons[0]?.pressed) mask |= 1 << 4;
    if (pad.buttons[1]?.pressed) mask |= 1 << 5;
  }
  return mask;
}

function loopFrame() {
  if (!running || !Module) return;
  const mask = heldKeys | pollGamepadMask();
  Module._openbof_web_push_input(mask);
  Module._openbof_web_step_ticks(1);
  updateHud();
  rafId = requestAnimationFrame(loopFrame);
}

function ensureUserDir() {
  if (!Module.FS.analyzePath("/user").exists) {
    Module.FS.mkdir("/user");
  }
}

function writeAndMountBytes(name, bytes) {
  ensureUserDir();
  const safeName = name.replace(/[^a-zA-Z0-9._-]/g, "_");
  const target = `/user/${safeName}`;
  Module.FS.writeFile(target, bytes);
  const ok = Module.ccall("openbof_web_mount_pack_file", "number", ["string"], [target]);
  logLine(ok ? `Mounted ${safeName} (${bytes.byteLength} bytes)` : `Failed to mount ${safeName}`);
  updateHud();
  return ok === 1;
}

function mountResolvedDisc(mount) {
  const target = mount.bfsPath || mount.cuePath;
  const cacheNote = mount.fromExtractedCache ? ", extracted cache hit" : "";
  if (target && mount.bfsPath) {
    const ok = Module.ccall("openbof_web_mount_pack_file", "number", ["string"], [mount.bfsPath]);
    logLine(
      ok
        ? `Mounted BFS ${mount.bfsPath} (${mount.totalBytes} bytes${cacheNote})`
        : `Failed to mount BFS ${mount.bfsPath}`,
    );
  } else {
    logLine(
      `Staged disc ${target} [${mount.format}, ${mount.tracks.length} track(s), ${mount.totalBytes} bytes${cacheNote}]`,
    );
  }
  updateHud();
}

async function mountUserFiles(fileList) {
  if (!Module || !fileList?.length) return;
  const discFiles = [];
  for (const file of fileList) {
    const data = new Uint8Array(await file.arrayBuffer());
    const lower = file.name.toLowerCase();
    if (lower.endsWith(".pk4") || lower.endsWith(".toml")) {
      writeAndMountBytes(file.name, data);
      continue;
    }
    const fmt = detectArchiveFormat(file.name, data, "auto");
    if (fmt === "7z" || fmt === "zip") {
      try {
        const mount = await extractAndMountDisc({
          bytes: data,
          name: file.name,
          format: fmt,
          entryCue: activeConfig?.disc?.entry_cue ?? "",
          extractorWasmUrl: activeConfig?.disc?.extractor_wasm_url ?? "",
          cacheMode: activeConfig?.disc?.cache ?? "indexeddb",
          fs: Module.FS,
          mountRoot: "/disc",
          onProgress: (loaded, total) => setProgress(`extract:${file.name}`, loaded, total),
        });
        mountResolvedDisc(mount);
      } catch (err) {
        logLine(`Archive mount failed (${file.name}): ${err.message}`);
      }
      el("progress-wrap").hidden = true;
      continue;
    }
    discFiles.push({ file, data });
  }
  if (discFiles.length > 0) {
    const stagedFiles = [];
    if (!Module.FS.analyzePath("/disc").exists) Module.FS.mkdir("/disc");
    for (const item of discFiles) {
      const rel = sanitizeArchivePath(item.file.name);
      const target = `/disc/${rel}`;
      Module.FS.writeFile(target, item.data);
      stagedFiles.push({ rel, path: target, bytes: item.data.byteLength });
    }
    try {
      const mount = resolveDiscMount(Module.FS, stagedFiles, {
        mountRoot: "/disc",
        entryCue: activeConfig?.disc?.entry_cue ?? "",
      });
      mountResolvedDisc({ ...mount, format: "local", fromExtractedCache: false });
    } catch (err) {
      logLine(`Disc staging failed: ${err.message}`);
    }
  }
}

async function importUserSaves(fileList) {
  if (!Module || !fileList?.length) return;
  for (const file of fileList) {
    try {
      const data = new Uint8Array(await file.arrayBuffer());
      const target = importSaveFile(Module.FS, file.name, data);
      logLine(`Imported save ${target} (${data.byteLength} bytes)`);
    } catch (err) {
      logLine(`Save import failed (${file.name}): ${err.message}`);
    }
  }
  Module._openbof_web_sync_saves();
}

function downloadSaves() {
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

async function loadSourcesToml() {
  let response;
  try {
    response = await fetch("./sources.toml", { cache: "no-store" });
  } catch {
    return;
  }
  if (!response.ok) {
    logLine("No ./sources.toml found. Use file picker or drag-and-drop.");
    return;
  }

  let cfg;
  try {
    cfg = parseAndValidateSourcesToml(await response.text());
  } catch (err) {
    logLine(`Invalid sources.toml: ${err.message}`);
    return;
  }
  activeConfig = cfg;
  updateHud();
  logLine(`Loaded sources.toml (schema ${cfg.schema}, renderer=${cfg.runtime.renderer}).`);

  if (cfg.disc.url) {
    const discName = cfg.disc.url.split("?")[0].split("#")[0].split("/").pop() || "disc.bin";
    const res = await fetchWithProgressAndCache({
      url: cfg.disc.url,
      expectedSha256: cfg.disc.sha256,
      cacheMode: cfg.disc.cache,
      onProgress: (loaded, total) => setProgress("disc", loaded, total),
    });
    logLine(`Disc fetched (${res.bytes.byteLength} bytes, cache=${res.fromCache}).`);
    try {
      const mount = await extractAndMountDisc({
        bytes: res.bytes,
        name: discName,
        format: cfg.disc.format,
        sha256: cfg.disc.sha256 ?? "",
        entryCue: cfg.disc.entry_cue ?? "",
        extractorWasmUrl: cfg.disc.extractor_wasm_url ?? "",
        cacheMode: cfg.disc.cache,
        fs: Module.FS,
        mountRoot: "/disc",
        onProgress: (loaded, total) => setProgress("extract:disc", loaded, total),
      });
      mountResolvedDisc(mount);
    } catch (err) {
      logLine(`Disc mount failed: ${err.message}`);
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
    writeAndMountBytes(`${mod.id}.pk4`, res.bytes);
  }

  for (const cat of cfg.catalogs) {
    const res = await fetchWithProgressAndCache({
      url: cat.url,
      expectedSha256: cat.sha256,
      cacheMode: cfg.disc.cache,
      onProgress: (loaded, total) => setProgress(`catalog:${cat.id}`, loaded, total),
    });
    ensureUserDir();
    Module.FS.writeFile(`/user/${cat.id}.toml`, res.bytes);
    logLine(`Loaded catalog ${cat.id} (${res.bytes.byteLength} bytes, cache=${res.fromCache}).`);
  }
  el("progress-wrap").hidden = true;
}

async function boot() {
  Module = await createOpenBOF({ canvas: el("canvas") });
  Module._openbof_web_init(1280, 720);
  el("badge").textContent = "Ready";
  for (const id of ["btn-run", "btn-step", "btn-sync", "btn-export"]) {
    el(id).disabled = false;
  }
  updateHud();
  logLine("OpenBOF WASM initialized.");
  await loadSourcesToml();

  el("btn-run").addEventListener("click", () => {
    running = !running;
    el("btn-run").textContent = running ? "Pause" : "Start";
    if (running) {
      rafId = requestAnimationFrame(loopFrame);
    } else {
      cancelAnimationFrame(rafId);
    }
  });
  el("btn-step").addEventListener("click", () => {
    Module._openbof_web_step_ticks(1);
    updateHud();
  });
  el("btn-sync").addEventListener("click", () => {
    Module._openbof_web_sync_saves();
    logLine("Synced /saves to persistent storage.");
  });
  el("btn-export").addEventListener("click", downloadSaves);
  el("file-input").addEventListener("change", (ev) => mountUserFiles(ev.target.files));
  el("save-input").addEventListener("change", (ev) => importUserSaves(ev.target.files));

  const dz = el("dropzone");
  dz.addEventListener("dragover", (ev) => {
    ev.preventDefault();
    dz.classList.add("dragging");
  });
  dz.addEventListener("dragleave", () => dz.classList.remove("dragging"));
  dz.addEventListener("drop", (ev) => {
    ev.preventDefault();
    dz.classList.remove("dragging");
    mountUserFiles(ev.dataTransfer?.files);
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

boot().catch((err) => {
  el("badge").textContent = "Error";
  logLine(`Boot failed: ${err}`);
});
