// Pure strict TypeScript ES module for parsing, validating, fetching, caching, and save I/O
// around OpenBOF's schema = 1 web sources.toml configuration.
// Works identically in browsers and Node.js with zero external dependencies.

export type CacheMode = "indexeddb" | "opfs" | "cache-api" | "none";
export type DiscFormat = "auto" | "7z" | "zip" | "cue" | "iso" | "bfs" | "folder" | "manifest";
export type SaveBackend = "idbfs" | "memfs";
export type SaveFormat = "mcr" | "mcd" | "srm" | "modern";
export type RendererKind = "webgl2" | "webgpu" | "null";

export type TomlScalar = boolean | number | string;
export type TomlValue = TomlScalar | TomlValue[];
export type TomlTable = Record<string, TomlValue>;
export type TomlRoot = Record<string, TomlValue | TomlTable | TomlTable[]>;

export interface SourceQueryParams {
  sourcesUrl: string | null;
  sourceUrl: string | null;
}

export interface DiscConfig {
  url: string | null;
  manifest: string | null;
  format: DiscFormat;
  entry_cue: string;
  extractor_wasm_url: string | null;
  sha256: string | null;
  cache: CacheMode;
}

export interface ModSourceConfig {
  id: string;
  url: string;
  sha256: string | null;
  enabled: boolean;
}

export interface CatalogSourceConfig {
  id: string;
  url: string;
  sha256: string | null;
}

export interface SavesConfig {
  backend: SaveBackend;
  formats: SaveFormat[];
}

export interface RuntimeConfig {
  renderer: RendererKind;
  threads: number;
  dev_mode: boolean;
  vanilla: boolean;
  locale: string;
}

export interface SourcesConfig {
  schema: 1;
  disc: DiscConfig;
  mods: ModSourceConfig[];
  catalogs: CatalogSourceConfig[];
  saves: SavesConfig;
  runtime: RuntimeConfig;
}

export interface CacheBucketLike {
  match(request: string): Promise<Response | undefined>;
  put(request: string, response: Response): Promise<void>;
  delete(request: string): Promise<boolean | void>;
}

export interface CacheStorageLike {
  open(cacheName: string): Promise<CacheBucketLike>;
}

export type FetchLike = (url: string) => Promise<Response>;
export type FetchProgressCallback = (loaded: number, total: number, fromCache: boolean) => void;

export interface FetchWithCacheOptions {
  url: string;
  expectedSha256?: string | null;
  cacheMode?: CacheMode;
  fetchImpl?: FetchLike;
  cachesImpl?: CacheStorageLike | undefined;
  onProgress?: FetchProgressCallback | null;
}

export interface FetchWithCacheResult {
  bytes: Uint8Array;
  fromCache: boolean;
}

export interface SaveVFS {
  analyzePath(path: string): { exists: boolean };
  mkdir(path: string): void;
  writeFile(path: string, data: Uint8Array): void;
  readFile(path: string): Uint8Array;
  readdir(path: string): string[];
}

interface OpfsWritableLike {
  write(data: Uint8Array): Promise<void>;
  close(): Promise<void>;
}

interface OpfsFileHandleLike {
  getFile(): Promise<Blob>;
  createWritable(): Promise<OpfsWritableLike>;
}

interface OpfsDirectoryHandleLike {
  getDirectoryHandle(name: string, options?: { create?: boolean }): Promise<OpfsDirectoryHandleLike>;
  getFileHandle(name: string, options?: { create?: boolean }): Promise<OpfsFileHandleLike>;
}

const SHA256_RE = /^[0-9a-f]{64}$/;
const ALLOWED_CACHE_MODES = new Set<CacheMode>(["indexeddb", "opfs", "cache-api", "none"]);
const ALLOWED_DISC_FORMATS = new Set<DiscFormat>(["auto", "7z", "zip", "cue", "iso", "bfs", "folder", "manifest"]);
const ALLOWED_SAVE_BACKENDS = new Set<SaveBackend>(["idbfs", "memfs"]);
const ALLOWED_SAVE_FORMATS = new Set<SaveFormat>(["mcr", "mcd", "srm", "modern"]);
const ALLOWED_RENDERERS = new Set<RendererKind>(["webgl2", "webgpu", "null"]);
const ALLOWED_SAVE_EXTS = new Set<string>([".mcr", ".mcd", ".srm", ".sav", ".json"]);

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function asUint8(bytes: Uint8Array | ArrayBufferLike | ArrayBufferView): Uint8Array {
  if (bytes instanceof Uint8Array) return bytes;
  if (ArrayBuffer.isView(bytes)) {
    return new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  }
  return new Uint8Array(bytes);
}

function toArrayBufferCopy(bytes: Uint8Array): ArrayBuffer {
  const copy = new Uint8Array(bytes.byteLength);
  copy.set(bytes);
  return copy.buffer;
}

function stripComment(line: string): string {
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

function parseTomlValue(raw: string): TomlValue {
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
    const items: TomlValue[] = [];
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

export function parseSimpleToml(text: string): TomlRoot {
  const root: TomlRoot = {};
  let current: TomlTable | TomlRoot = root;

  const lines = String(text).split(/\r?\n/);
  for (let lineNo = 0; lineNo < lines.length; lineNo += 1) {
    const cleaned = stripComment(lines[lineNo] ?? "").trim();
    if (!cleaned) continue;

    if (cleaned.startsWith("[[") && cleaned.endsWith("]]")) {
      const name = cleaned.slice(2, -2).trim();
      if (!name) throw new Error(`Line ${lineNo + 1}: empty array table name`);
      const existing = root[name];
      const arr: TomlTable[] = Array.isArray(existing) ? (existing as TomlTable[]) : [];
      if (!Array.isArray(existing)) root[name] = arr;
      const entry: TomlTable = {};
      arr.push(entry);
      current = entry;
      continue;
    }

    if (cleaned.startsWith("[") && cleaned.endsWith("]")) {
      const name = cleaned.slice(1, -1).trim();
      if (!name) throw new Error(`Line ${lineNo + 1}: empty table name`);
      const existing = root[name];
      if (!isRecord(existing)) {
        root[name] = {};
      }
      current = root[name] as TomlTable;
      continue;
    }

    const eq = cleaned.indexOf("=");
    if (eq <= 0) throw new Error(`Line ${lineNo + 1}: expected key = value`);
    const key = cleaned.slice(0, eq).trim();
    const rawVal = cleaned.slice(eq + 1);
    (current as Record<string, TomlValue>)[key] = parseTomlValue(rawVal);
  }

  return root;
}

export function assertSafeUrl(url: unknown, field = "url"): asserts url is string {
  if (typeof url !== "string" || !url.trim()) {
    throw new Error(`${field} must be a non-empty URL string`);
  }
  if (url.startsWith("./") || url.startsWith("/")) return;
  let parsed: URL;
  try {
    parsed = new URL(url);
  } catch {
    throw new Error(`${field} is not a valid URL: ${url}`);
  }
  if (parsed.protocol !== "https:" && parsed.protocol !== "http:") {
    throw new Error(`${field} uses disallowed scheme '${parsed.protocol}'`);
  }
}

export function parseSourceQueryParams(search = ""): SourceQueryParams {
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

function assertOptionalSha256(value: unknown, field: string): string | null {
  if (value === undefined) return null;
  if (typeof value !== "string" || !SHA256_RE.test(value)) {
    throw new Error(`${field} must be 64 lowercase hex characters`);
  }
  return value;
}

export function parseAndValidateSourcesToml(text: string): SourcesConfig {
  const raw = parseSimpleToml(text);
  if (raw.schema !== 1 || typeof raw.schema !== "number") {
    throw new Error(`sources.toml schema must be integer 1 (got ${JSON.stringify(raw.schema)})`);
  }

  const discRaw = raw.disc ?? {};
  if (!isRecord(discRaw)) {
    throw new Error("[disc] must be a table");
  }
  let discUrl: string | null = null;
  if (discRaw.url !== undefined) {
    assertSafeUrl(discRaw.url, "disc.url");
    discUrl = discRaw.url;
  }
  let discManifest: string | null = null;
  if (discRaw.manifest !== undefined) {
    assertSafeUrl(discRaw.manifest, "disc.manifest");
    discManifest = discRaw.manifest;
  }
  let extractorWasmUrl: string | null = null;
  if (discRaw.extractor_wasm_url !== undefined && discRaw.extractor_wasm_url !== "") {
    assertSafeUrl(discRaw.extractor_wasm_url, "disc.extractor_wasm_url");
    extractorWasmUrl = discRaw.extractor_wasm_url;
  }
  const discSha256 = assertOptionalSha256(discRaw.sha256, "disc.sha256");
  const discFormatRaw = discRaw.format ?? "auto";
  if (typeof discFormatRaw !== "string" || !ALLOWED_DISC_FORMATS.has(discFormatRaw as DiscFormat)) {
    throw new Error(
      `disc.format must be one of auto, 7z, zip, cue, iso, bfs, folder, manifest (got ${String(discFormatRaw)})`,
    );
  }
  const discFormat = discFormatRaw as DiscFormat;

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
  const cacheModeRaw = discRaw.cache ?? "indexeddb";
  if (typeof cacheModeRaw !== "string" || !ALLOWED_CACHE_MODES.has(cacheModeRaw as CacheMode)) {
    throw new Error(
      `disc.cache must be one of indexeddb, opfs, cache-api, none (got ${String(cacheModeRaw)})`,
    );
  }
  const cacheMode = cacheModeRaw as CacheMode;

  const mods: ModSourceConfig[] = [];
  if (raw.mods !== undefined) {
    if (!Array.isArray(raw.mods)) throw new Error("[[mods]] must be an array of tables");
    const seen = new Set<string>();
    for (let i = 0; i < raw.mods.length; i += 1) {
      const m = raw.mods[i];
      if (!isRecord(m) || typeof m.id !== "string" || !m.id.trim()) {
        throw new Error(`mods[${i}].id must be a non-empty string`);
      }
      if (seen.has(m.id)) throw new Error(`duplicate mod id '${m.id}'`);
      seen.add(m.id);
      assertSafeUrl(m.url, `mods[${i}].url`);
      const modSha = assertOptionalSha256(m.sha256, `mods[${i}].sha256`);
      mods.push({
        id: m.id,
        url: m.url,
        sha256: modSha,
        enabled: m.enabled !== false,
      });
    }
  }

  const catalogs: CatalogSourceConfig[] = [];
  if (raw.catalogs !== undefined) {
    if (!Array.isArray(raw.catalogs)) throw new Error("[[catalogs]] must be an array of tables");
    const seen = new Set<string>();
    for (let i = 0; i < raw.catalogs.length; i += 1) {
      const c = raw.catalogs[i];
      if (!isRecord(c) || typeof c.id !== "string" || !c.id.trim()) {
        throw new Error(`catalogs[${i}].id must be a non-empty string`);
      }
      if (seen.has(c.id)) throw new Error(`duplicate catalog id '${c.id}'`);
      seen.add(c.id);
      assertSafeUrl(c.url, `catalogs[${i}].url`);
      const catSha = assertOptionalSha256(c.sha256, `catalogs[${i}].sha256`);
      catalogs.push({
        id: c.id,
        url: c.url,
        sha256: catSha,
      });
    }
  }

  const savesRaw = raw.saves ?? {};
  if (!isRecord(savesRaw)) {
    throw new Error("[saves] must be a table");
  }
  const saveBackendRaw = savesRaw.backend ?? "idbfs";
  if (typeof saveBackendRaw !== "string" || !ALLOWED_SAVE_BACKENDS.has(saveBackendRaw as SaveBackend)) {
    throw new Error(`saves.backend must be idbfs or memfs (got ${String(saveBackendRaw)})`);
  }
  const saveBackend = saveBackendRaw as SaveBackend;

  const saveFormatsRaw = savesRaw.formats ?? ["mcr", "mcd", "srm", "modern"];
  if (!Array.isArray(saveFormatsRaw) || saveFormatsRaw.length === 0) {
    throw new Error("saves.formats must be a non-empty array");
  }
  const saveFormats: SaveFormat[] = [];
  for (const fmt of saveFormatsRaw) {
    if (typeof fmt !== "string" || !ALLOWED_SAVE_FORMATS.has(fmt as SaveFormat)) {
      throw new Error(`saves.formats contains unsupported format '${String(fmt)}'`);
    }
    saveFormats.push(fmt as SaveFormat);
  }

  const runtimeRaw = raw.runtime ?? {};
  if (!isRecord(runtimeRaw)) {
    throw new Error("[runtime] must be a table");
  }
  const rendererRaw = runtimeRaw.renderer ?? "webgl2";
  if (typeof rendererRaw !== "string" || !ALLOWED_RENDERERS.has(rendererRaw as RendererKind)) {
    throw new Error(`runtime.renderer must be webgl2, webgpu, or null (got ${String(rendererRaw)})`);
  }
  const renderer = rendererRaw as RendererKind;

  const threads = runtimeRaw.threads ?? 1;
  if (typeof threads !== "number" || !Number.isInteger(threads) || threads < 1 || threads > 16) {
    throw new Error(`runtime.threads must be an integer between 1 and 16 (got ${String(threads)})`);
  }
  const locale = runtimeRaw.locale ?? "en";
  if (typeof locale !== "string" || !locale.trim()) {
    throw new Error("runtime.locale must be a non-empty string");
  }

  return {
    schema: 1,
    disc: {
      url: discUrl,
      manifest: discManifest,
      format: discFormat,
      entry_cue: entryCue,
      extractor_wasm_url: extractorWasmUrl,
      sha256: discSha256,
      cache: cacheMode,
    },
    mods,
    catalogs,
    saves: {
      backend: saveBackend,
      formats: saveFormats,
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

export async function sha256Hex(bytes: Uint8Array | ArrayBufferLike | ArrayBufferView): Promise<string> {
  const view = asUint8(bytes);
  const digest = await globalThis.crypto.subtle.digest("SHA-256", toArrayBufferCopy(view));
  return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

function concatChunks(chunks: Uint8Array[], total: number): Uint8Array {
  const out = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    out.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return out;
}

function openCacheDb(): Promise<IDBDatabase> {
  return new Promise((resolve, reject) => {
    const req = globalThis.indexedDB.open("openbof-source-cache", 1);
    req.onupgradeneeded = () => {
      req.result.createObjectStore("blobs");
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function idbGet(url: string): Promise<Uint8Array | null> {
  if (typeof globalThis.indexedDB === "undefined") return null;
  const db = await openCacheDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction("blobs", "readonly");
    const req = tx.objectStore("blobs").get(url);
    req.onsuccess = () => resolve(req.result ? new Uint8Array(req.result as ArrayBuffer) : null);
    req.onerror = () => reject(req.error);
  });
}

async function idbPut(url: string, bytes: Uint8Array): Promise<void> {
  if (typeof globalThis.indexedDB === "undefined") return;
  const db = await openCacheDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction("blobs", "readwrite");
    tx.objectStore("blobs").put(toArrayBufferCopy(bytes), url);
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error);
  });
}

async function opfsKeyForUrl(url: string): Promise<string> {
  const hash = await sha256Hex(new TextEncoder().encode(url));
  return `src-${hash}`;
}

async function getOpfsRoot(): Promise<OpfsDirectoryHandleLike | null> {
  const nav = globalThis.navigator as { storage?: { getDirectory?: () => Promise<OpfsDirectoryHandleLike> } } | undefined;
  if (!nav?.storage?.getDirectory) return null;
  return nav.storage.getDirectory();
}

async function opfsGet(url: string): Promise<Uint8Array | null> {
  const rootDir = await getOpfsRoot();
  if (!rootDir) return null;
  try {
    const dir = await rootDir.getDirectoryHandle("openbof-source-cache", { create: false });
    const fh = await dir.getFileHandle(await opfsKeyForUrl(url), { create: false });
    return new Uint8Array(await (await fh.getFile()).arrayBuffer());
  } catch {
    return null;
  }
}

async function opfsPut(url: string, bytes: Uint8Array): Promise<void> {
  const rootDir = await getOpfsRoot();
  if (!rootDir) return;
  try {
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
  cachesImpl = globalThis.caches as CacheStorageLike | undefined,
  onProgress = null,
}: FetchWithCacheOptions): Promise<FetchWithCacheResult> {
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
  let bytes: Uint8Array;
  if (response.body && typeof response.body.getReader === "function") {
    const reader = response.body.getReader();
    const chunks: Uint8Array[] = [];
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
    await cache.put(
      url,
      new Response(toArrayBufferCopy(bytes), { headers: { "content-type": "application/octet-stream" } }),
    );
  } else if (cacheMode === "indexeddb") {
    await idbPut(url, bytes);
  }

  return { bytes, fromCache: false };
}

export function sanitizeSaveName(filename: string): string {
  const safe = String(filename).replace(/[^a-zA-Z0-9._-]/g, "_");
  const dot = safe.lastIndexOf(".");
  const ext = dot >= 0 ? safe.slice(dot).toLowerCase() : "";
  if (!ALLOWED_SAVE_EXTS.has(ext)) {
    throw new Error(`Unsupported save format '${ext}' (expected .mcr, .mcd, .srm, .sav, or .json)`);
  }
  return safe;
}

export function importSaveFile(
  fs: SaveVFS,
  filename: string,
  bytes: Uint8Array | ArrayBufferLike | ArrayBufferView,
): string {
  const safe = sanitizeSaveName(filename);
  if (!fs.analyzePath("/saves").exists) {
    fs.mkdir("/saves");
  }
  const target = `/saves/${safe}`;
  fs.writeFile(target, asUint8(bytes));
  return target;
}

export function exportSaveFiles(fs: SaveVFS): Record<string, number[]> {
  if (!fs.analyzePath("/saves").exists) return {};
  const bundle: Record<string, number[]> = {};
  for (const name of fs.readdir("/saves")) {
    if (name === "." || name === "..") continue;
    bundle[name] = Array.from(fs.readFile(`/saves/${name}`));
  }
  return bundle;
}
