// Pure ES module for parsing, validating, fetching, caching, and save I/O
// around OpenBOF's schema = 1 web sources.toml configuration.
// Works identically in browsers and Node.js with zero external dependencies.

const SHA256_RE = /^[0-9a-f]{64}$/;
const ALLOWED_CACHE_MODES = new Set(["indexeddb", "opfs", "cache-api", "none"]);
const ALLOWED_DISC_FORMATS = new Set(["auto", "7z", "zip", "cue", "iso", "bfs", "folder", "manifest"]);
const ALLOWED_SAVE_BACKENDS = new Set(["idbfs", "memfs"]);
const ALLOWED_SAVE_FORMATS = new Set(["mcr", "mcd", "srm", "modern"]);
const ALLOWED_RENDERERS = new Set(["webgl2", "webgpu", "null"]);
const ALLOWED_SAVE_EXTS = new Set([".mcr", ".mcd", ".srm", ".sav", ".json"]);

function stripComment(line) {
  let inQuotes = false;
  for (let i = 0; i < line.length; i += 1) {
    const ch = line[i];
    if (ch === '"' && line[i - 1] !== "\\") {
      inQuotes = !inQuotes;
    } else if (ch === "#" && !inQuotes) {
      return line.slice(0, i);
    }
  }
  return line;
}

function parseTomlValue(raw) {
  const value = raw.trim();
  if (value === "true") return true;
  if (value === "false") return false;
  if (/^-?\d+$/.test(value)) return Number.parseInt(value, 10);
  if (value.startsWith('"') && value.endsWith('"') && value.length >= 2) {
    return value.slice(1, -1).replace(/\\(["\\])/g, "$1");
  }
  if (value.startsWith("[") && value.endsWith("]")) {
    const inner = value.slice(1, -1).trim();
    if (!inner) return [];
    const items = [];
    let current = "";
    let inQuotes = false;
    for (let i = 0; i < inner.length; i += 1) {
      const ch = inner[i];
      if (ch === '"' && inner[i - 1] !== "\\") {
        inQuotes = !inQuotes;
        current += ch;
      } else if (ch === "," && !inQuotes) {
        if (current.trim()) items.push(parseTomlValue(current));
        current = "";
      } else {
        current += ch;
      }
    }
    if (current.trim()) items.push(parseTomlValue(current));
    return items;
  }
  throw new Error(`Unsupported TOML value: ${value}`);
}

export function parseSimpleToml(text) {
  const root = {};
  let current = root;

  const lines = String(text).split(/\r?\n/);
  for (let lineNo = 0; lineNo < lines.length; lineNo += 1) {
    const cleaned = stripComment(lines[lineNo]).trim();
    if (!cleaned) continue;

    if (cleaned.startsWith("[[") && cleaned.endsWith("]]")) {
      const name = cleaned.slice(2, -2).trim();
      if (!name) throw new Error(`Line ${lineNo + 1}: empty array table name`);
      if (!Array.isArray(root[name])) root[name] = [];
      const entry = {};
      root[name].push(entry);
      current = entry;
      continue;
    }

    if (cleaned.startsWith("[") && cleaned.endsWith("]")) {
      const name = cleaned.slice(1, -1).trim();
      if (!name) throw new Error(`Line ${lineNo + 1}: empty table name`);
      if (!root[name] || typeof root[name] !== "object" || Array.isArray(root[name])) {
        root[name] = {};
      }
      current = root[name];
      continue;
    }

    const eq = cleaned.indexOf("=");
    if (eq <= 0) throw new Error(`Line ${lineNo + 1}: expected key = value`);
    const key = cleaned.slice(0, eq).trim();
    const rawVal = cleaned.slice(eq + 1);
    current[key] = parseTomlValue(rawVal);
  }

  return root;
}

export function assertSafeUrl(url, field = "url") {
  if (typeof url !== "string" || !url.trim()) {
    throw new Error(`${field} must be a non-empty URL string`);
  }
  if (url.startsWith("./") || url.startsWith("/")) return;
  let parsed;
  try {
    parsed = new URL(url);
  } catch {
    throw new Error(`${field} is not a valid URL: ${url}`);
  }
  if (parsed.protocol !== "https:" && parsed.protocol !== "http:") {
    throw new Error(`${field} uses disallowed scheme '${parsed.protocol}'`);
  }
}

export function parseSourceQueryParams(search = "") {
  const params = new URLSearchParams(search);
  const sourcesUrl = params.get("sources");
  const sourceUrl = params.get("source") ?? params.get("disc");
  if (sourcesUrl !== null && sourcesUrl.trim() !== "") {
    assertSafeUrl(sourcesUrl.trim(), "sources");
  }
  if (sourceUrl !== null && sourceUrl.trim() !== "") {
    assertSafeUrl(sourceUrl.trim(), "source");
  }
  return {
    sourcesUrl: sourcesUrl && sourcesUrl.trim() !== "" ? sourcesUrl.trim() : null,
    sourceUrl: sourceUrl && sourceUrl.trim() !== "" ? sourceUrl.trim() : null,
  };
}

function assertOptionalSha256(value, field) {
  if (value === undefined) return;
  if (typeof value !== "string" || !SHA256_RE.test(value)) {
    throw new Error(`${field} must be 64 lowercase hex characters`);
  }
}

export function parseAndValidateSourcesToml(text) {
  const raw = parseSimpleToml(text);
  if (raw.schema !== 1 || typeof raw.schema !== "number") {
    throw new Error(`sources.toml schema must be integer 1 (got ${JSON.stringify(raw.schema)})`);
  }

  const discRaw = raw.disc ?? {};
  if (typeof discRaw !== "object" || Array.isArray(discRaw)) {
    throw new Error("[disc] must be a table");
  }
  if (discRaw.url !== undefined) assertSafeUrl(discRaw.url, "disc.url");
  if (discRaw.manifest !== undefined) assertSafeUrl(discRaw.manifest, "disc.manifest");
  if (discRaw.extractor_wasm_url !== undefined && discRaw.extractor_wasm_url !== "") {
    assertSafeUrl(discRaw.extractor_wasm_url, "disc.extractor_wasm_url");
  }
  assertOptionalSha256(discRaw.sha256, "disc.sha256");
  const discFormat = discRaw.format ?? "auto";
  if (!ALLOWED_DISC_FORMATS.has(discFormat)) {
    throw new Error(
      `disc.format must be one of auto, 7z, zip, cue, iso, bfs, folder, manifest (got ${discFormat})`,
    );
  }
  const entryCue = discRaw.entry_cue ?? "";
  if (typeof entryCue !== "string") {
    throw new Error("disc.entry_cue must be a string");
  }
  if (
    entryCue !== "" &&
    (entryCue.startsWith("/") || entryCue.startsWith("\\") || entryCue.includes(".."))
  ) {
    throw new Error("disc.entry_cue must be a safe relative path");
  }
  const cacheMode = discRaw.cache ?? "indexeddb";
  if (!ALLOWED_CACHE_MODES.has(cacheMode)) {
    throw new Error(
      `disc.cache must be one of indexeddb, opfs, cache-api, none (got ${cacheMode})`,
    );
  }

  const mods = [];
  if (raw.mods !== undefined) {
    if (!Array.isArray(raw.mods)) throw new Error("[[mods]] must be an array of tables");
    const seen = new Set();
    for (let i = 0; i < raw.mods.length; i += 1) {
      const m = raw.mods[i];
      if (!m || typeof m.id !== "string" || !m.id.trim()) {
        throw new Error(`mods[${i}].id must be a non-empty string`);
      }
      if (seen.has(m.id)) throw new Error(`duplicate mod id '${m.id}'`);
      seen.add(m.id);
      assertSafeUrl(m.url, `mods[${i}].url`);
      assertOptionalSha256(m.sha256, `mods[${i}].sha256`);
      mods.push({
        id: m.id,
        url: m.url,
        sha256: m.sha256 ?? null,
        enabled: m.enabled !== false,
      });
    }
  }

  const catalogs = [];
  if (raw.catalogs !== undefined) {
    if (!Array.isArray(raw.catalogs)) throw new Error("[[catalogs]] must be an array of tables");
    const seen = new Set();
    for (let i = 0; i < raw.catalogs.length; i += 1) {
      const c = raw.catalogs[i];
      if (!c || typeof c.id !== "string" || !c.id.trim()) {
        throw new Error(`catalogs[${i}].id must be a non-empty string`);
      }
      if (seen.has(c.id)) throw new Error(`duplicate catalog id '${c.id}'`);
      seen.add(c.id);
      assertSafeUrl(c.url, `catalogs[${i}].url`);
      assertOptionalSha256(c.sha256, `catalogs[${i}].sha256`);
      catalogs.push({
        id: c.id,
        url: c.url,
        sha256: c.sha256 ?? null,
      });
    }
  }

  const savesRaw = raw.saves ?? {};
  const saveBackend = savesRaw.backend ?? "idbfs";
  if (!ALLOWED_SAVE_BACKENDS.has(saveBackend)) {
    throw new Error(`saves.backend must be idbfs or memfs (got ${saveBackend})`);
  }
  const saveFormats = savesRaw.formats ?? ["mcr", "mcd", "srm", "modern"];
  if (!Array.isArray(saveFormats) || saveFormats.length === 0) {
    throw new Error("saves.formats must be a non-empty array");
  }
  for (const fmt of saveFormats) {
    if (!ALLOWED_SAVE_FORMATS.has(fmt)) {
      throw new Error(`saves.formats contains unsupported format '${fmt}'`);
    }
  }

  const runtimeRaw = raw.runtime ?? {};
  const renderer = runtimeRaw.renderer ?? "webgl2";
  if (!ALLOWED_RENDERERS.has(renderer)) {
    throw new Error(`runtime.renderer must be webgl2, webgpu, or null (got ${renderer})`);
  }
  const threads = runtimeRaw.threads ?? 1;
  if (!Number.isInteger(threads) || threads < 1 || threads > 16) {
    throw new Error(`runtime.threads must be an integer between 1 and 16 (got ${threads})`);
  }
  const locale = runtimeRaw.locale ?? "en";
  if (typeof locale !== "string" || !locale.trim()) {
    throw new Error("runtime.locale must be a non-empty string");
  }

  return {
    schema: 1,
    disc: {
      url: discRaw.url ?? null,
      manifest: discRaw.manifest ?? null,
      format: discFormat,
      entry_cue: entryCue,
      extractor_wasm_url: discRaw.extractor_wasm_url || null,
      sha256: discRaw.sha256 ?? null,
      cache: cacheMode,
    },
    mods,
    catalogs,
    saves: {
      backend: saveBackend,
      formats: [...saveFormats],
    },
    runtime: {
      renderer,
      threads,
      dev_mode: Boolean(runtimeRaw.dev_mode ?? false),
      vanilla: Boolean(runtimeRaw.vanilla ?? false),
      locale,
    },
  };
}

export async function sha256Hex(bytes) {
  const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const digest = await globalThis.crypto.subtle.digest("SHA-256", view);
  return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

function concatChunks(chunks, total) {
  const out = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    out.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return out;
}

function openCacheDb() {
  return new Promise((resolve, reject) => {
    const req = globalThis.indexedDB.open("openbof-source-cache", 1);
    req.onupgradeneeded = () => {
      req.result.createObjectStore("blobs");
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function idbGet(url) {
  if (typeof globalThis.indexedDB === "undefined") return null;
  const db = await openCacheDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction("blobs", "readonly");
    const req = tx.objectStore("blobs").get(url);
    req.onsuccess = () => resolve(req.result ? new Uint8Array(req.result) : null);
    req.onerror = () => reject(req.error);
  });
}

async function idbPut(url, bytes) {
  if (typeof globalThis.indexedDB === "undefined") return;
  const db = await openCacheDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction("blobs", "readwrite");
    tx.objectStore("blobs").put(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength), url);
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error);
  });
}

async function opfsKeyForUrl(url) {
  const hash = await sha256Hex(new TextEncoder().encode(url));
  return `src-${hash}`;
}

async function opfsGet(url) {
  if (!globalThis.navigator?.storage?.getDirectory) return null;
  try {
    const rootDir = await globalThis.navigator.storage.getDirectory();
    const dir = await rootDir.getDirectoryHandle("openbof-source-cache", { create: false });
    const fh = await dir.getFileHandle(await opfsKeyForUrl(url), { create: false });
    return new Uint8Array(await (await fh.getFile()).arrayBuffer());
  } catch {
    return null;
  }
}

async function opfsPut(url, bytes) {
  if (!globalThis.navigator?.storage?.getDirectory) return;
  try {
    const rootDir = await globalThis.navigator.storage.getDirectory();
    const dir = await rootDir.getDirectoryHandle("openbof-source-cache", { create: true });
    const fh = await dir.getFileHandle(await opfsKeyForUrl(url), { create: true });
    const writable = await fh.createWritable();
    await writable.write(bytes);
    await writable.close();
  } catch {
    // Ignore quota or unavailable OPFS errors.
  }
}

export async function fetchWithProgressAndCache({
  url,
  expectedSha256 = null,
  cacheMode = "none",
  fetchImpl = globalThis.fetch,
  cachesImpl = globalThis.caches,
  onProgress = null,
}) {
  if (cacheMode === "opfs") {
    const hit = await opfsGet(url);
    if (hit && (!expectedSha256 || (await sha256Hex(hit)) === expectedSha256)) {
      if (onProgress) onProgress(hit.byteLength, hit.byteLength, true);
      return { bytes: hit, fromCache: true };
    }
  } else if (cacheMode === "cache-api" && cachesImpl) {
    const cache = await cachesImpl.open("openbof-sources-v1");
    const hit = await cache.match(url);
    if (hit) {
      const bytes = new Uint8Array(await hit.arrayBuffer());
      if (!expectedSha256 || (await sha256Hex(bytes)) === expectedSha256) {
        if (onProgress) onProgress(bytes.byteLength, bytes.byteLength, true);
        return { bytes, fromCache: true };
      }
      await cache.delete(url);
    }
  } else if (cacheMode === "indexeddb") {
    const hit = await idbGet(url);
    if (hit && (!expectedSha256 || (await sha256Hex(hit)) === expectedSha256)) {
      if (onProgress) onProgress(hit.byteLength, hit.byteLength, true);
      return { bytes: hit, fromCache: true };
    }
  }

  const response = await fetchImpl(url);
  if (!response.ok) {
    throw new Error(`HTTP ${response.status} while fetching ${url}`);
  }

  const total = Number.parseInt(response.headers?.get?.("content-length") ?? "0", 10) || 0;
  let bytes;
  if (response.body && typeof response.body.getReader === "function") {
    const reader = response.body.getReader();
    const chunks = [];
    let loaded = 0;
    while (true) {
      const { done, value } = await reader.read();
      if (done) break;
      const chunk = value instanceof Uint8Array ? value : new Uint8Array(value);
      chunks.push(chunk);
      loaded += chunk.byteLength;
      if (onProgress) onProgress(loaded, total, false);
    }
    bytes = concatChunks(chunks, loaded);
  } else {
    bytes = new Uint8Array(await response.arrayBuffer());
    if (onProgress) onProgress(bytes.byteLength, bytes.byteLength, false);
  }

  if (expectedSha256) {
    const actual = await sha256Hex(bytes);
    if (actual !== expectedSha256) {
      throw new Error(`SHA-256 mismatch for ${url}: expected ${expectedSha256}, got ${actual}`);
    }
  }

  if (cacheMode === "opfs") {
    await opfsPut(url, bytes);
  } else if (cacheMode === "cache-api" && cachesImpl) {
    const cache = await cachesImpl.open("openbof-sources-v1");
    await cache.put(url, new Response(bytes, { headers: { "content-type": "application/octet-stream" } }));
  } else if (cacheMode === "indexeddb") {
    await idbPut(url, bytes);
  }

  return { bytes, fromCache: false };
}

export function sanitizeSaveName(filename) {
  const safe = String(filename).replace(/[^a-zA-Z0-9._-]/g, "_");
  const dot = safe.lastIndexOf(".");
  const ext = dot >= 0 ? safe.slice(dot).toLowerCase() : "";
  if (!ALLOWED_SAVE_EXTS.has(ext)) {
    throw new Error(`Unsupported save format '${ext}' (expected .mcr, .mcd, .srm, .sav, or .json)`);
  }
  return safe;
}

export function importSaveFile(fs, filename, bytes) {
  const safe = sanitizeSaveName(filename);
  if (!fs.analyzePath("/saves").exists) {
    fs.mkdir("/saves");
  }
  const target = `/saves/${safe}`;
  fs.writeFile(target, bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes));
  return target;
}

export function exportSaveFiles(fs) {
  if (!fs.analyzePath("/saves").exists) return {};
  const bundle = {};
  for (const name of fs.readdir("/saves")) {
    if (name === "." || name === "..") continue;
    bundle[name] = Array.from(fs.readFile(`/saves/${name}`));
  }
  return bundle;
}
