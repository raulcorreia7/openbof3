// Modular Emscripten .7z / .zip -> VFS -> .cue -> disc / .bfs extraction pipeline.
// Works identically in browsers and Node.js with zero external dependencies.

import {
  assertSafeUrl,
  fetchWithProgressAndCache,
  type CacheMode,
  type CacheStorageLike,
  type DiscFormat,
  type FetchLike,
} from "./sources_loader.ts";

export type BinaryInput = Uint8Array | ArrayBufferLike | ArrayBufferView;

export interface ArchiveEntry {
  path: string;
  data: Uint8Array;
}

export interface StagedFile {
  rel: string;
  path: string;
  bytes: number;
}

export interface CueReference {
  name: string;
  type: string;
}

export interface ResolvedTrack {
  name: string;
  path: string;
  type: string;
  bytes: number;
}

export interface DiscMountResult {
  kind: "cue" | "bfs" | "folder";
  cuePath: string | null;
  bfsPath: string | null;
  folderPath: string;
  tracks: ResolvedTrack[];
  fileCount: number;
  totalBytes: number;
}

export interface MountedDiscResult extends DiscMountResult {
  format: DiscFormat | "local";
  sha256?: string;
  fromExtractedCache: boolean;
  stagedFiles?: StagedFile[];
}

export interface VFSStatLike {
  mode: number;
  isDir?: boolean;
}

export interface ArchiveVFS {
  analyzePath?(path: string): { exists: boolean };
  mkdir(path: string): void;
  mkdirTree?(path: string): void;
  writeFile(path: string, data: Uint8Array): void;
  readFile(path: string): BinaryInput;
  readdir(path: string): string[];
  stat(path: string): VFSStatLike;
  isDir?(mode: number): boolean;
}

export interface SevenZipModuleLike {
  FS: ArchiveVFS;
  callMain(argv: string[]): number | void;
}

export type SevenZipProgressFn = (loaded: number, total: number) => void;
export type DiscSourceProgressFn = (label: string, loaded: number, total: number) => void;

export interface SevenZipAdapter {
  extract?: (
    bytes: Uint8Array,
    options?: { onProgress?: SevenZipProgressFn | null | undefined },
  ) => Promise<Iterable<{ path: string; data: BinaryInput }> | Map<string, BinaryInput>>;
  createModule?: () => Promise<SevenZipModuleLike>;
}

export type Load7zWasmFn = (url: string) => Promise<SevenZipAdapter>;

export interface Extract7zOptions {
  adapter?: SevenZipAdapter | null;
  extractorWasmUrl?: string;
  load7zWasm?: Load7zWasmFn | null;
  onProgress?: SevenZipProgressFn | null;
}

export interface ExtractedCacheStore {
  get(key: string): Promise<BinaryInput | null | undefined>;
  put(key: string, bundle: Uint8Array): Promise<void>;
}

export interface ResolveDiscMountOptions {
  mountRoot?: string;
  entryCue?: string;
}

export interface ExtractAndMountOptions {
  bytes: BinaryInput;
  name?: string;
  format?: DiscFormat | string;
  sha256?: string;
  entryCue?: string;
  extractorWasmUrl?: string;
  cacheMode?: CacheMode;
  cacheStore?: ExtractedCacheStore | null;
  adapter?: SevenZipAdapter | null;
  load7zWasm?: Load7zWasmFn | null;
  fs: ArchiveVFS;
  mountRoot?: string;
  onProgress?: SevenZipProgressFn | null;
}

export interface FetchDiscSourceOptions {
  url: string;
  format?: DiscFormat | string;
  sha256?: string;
  entryCue?: string;
  extractorWasmUrl?: string;
  cacheMode?: CacheMode;
  fetchImpl?: FetchLike;
  cachesImpl?: CacheStorageLike | undefined;
  cacheStore?: ExtractedCacheStore | null;
  adapter?: SevenZipAdapter | null;
  load7zWasm?: Load7zWasmFn | null;
  fs: ArchiveVFS;
  mountRoot?: string;
  onProgress?: DiscSourceProgressFn | null;
}

export interface PickedFileLike {
  name: string;
  size?: number;
  webkitRelativePath?: string;
  arrayBuffer(): Promise<ArrayBuffer>;
}

interface FileSystemEntryLike {
  name: string;
  isFile: boolean;
  isDirectory: boolean;
  file?(success: (file: PickedFileLike) => void, error?: (err: unknown) => void): void;
  createReader?(): {
    readEntries(success: (entries: FileSystemEntryLike[]) => void, error?: (err: unknown) => void): void;
  };
}

interface DataTransferItemLike {
  webkitGetAsEntry?: () => FileSystemEntryLike | null;
}

export interface DataTransferLike {
  items?: ArrayLike<DataTransferItemLike> | null;
  files?: ArrayLike<PickedFileLike> | null;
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

interface GlobalWithSevenZip {
  SevenZip?: () => Promise<SevenZipModuleLike>;
}

export const SEVEN_ZIP_MAGIC = new Uint8Array([0x37, 0x7a, 0xbc, 0xaf, 0x27, 0x1c]);
const ZIP_LOCAL_SIG = 0x04034b50;
const ZIP_CENTRAL_SIG = 0x02014b50;
const ZIP_EOCD_SIG = 0x06054b50;
const ALLOWED_FORMATS = new Set<DiscFormat>(["auto", "7z", "zip", "cue", "iso", "bfs", "folder", "manifest"]);
const TRACK_EXTS = new Set<string>([".bin", ".img", ".iso", ".bfs", ".raw"]);
const PS1_EXE_RE = /^(?:slus|sces|slps|sles|scps|scus)_\d{3}\.\d{2}$/i;
const SHA256_RE = /^[0-9a-f]{64}$/;
const IDB_NAME = "openbof-extracted-cache";
const IDB_STORE = "bundles";
const CACHE_API_NAME = "openbof-extracted-cache-v1";
const OPFS_DIR_NAME = "openbof-extracted";

function toUint8(data: BinaryInput): Uint8Array {
  if (data instanceof Uint8Array) return data;
  if (ArrayBuffer.isView(data)) {
    return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  }
  return new Uint8Array(data);
}

function toArrayBufferCopy(data: BinaryInput): ArrayBuffer {
  const view = toUint8(data);
  const copy = new Uint8Array(view.byteLength);
  copy.set(view);
  return copy.buffer;
}

function bytesToHex(buffer: BinaryInput): string {
  return Array.from(toUint8(buffer), (b) => b.toString(16).padStart(2, "0")).join("");
}

export async function computeSHA256(bytes: BinaryInput): Promise<string> {
  if (!globalThis.crypto?.subtle) {
    throw new Error("Web Crypto subtle.digest is unavailable for SHA-256");
  }
  return bytesToHex(await globalThis.crypto.subtle.digest("SHA-256", toArrayBufferCopy(bytes)));
}

export async function verifySHA256(bytes: BinaryInput, expectedHex?: string | null): Promise<string> {
  const actual = await computeSHA256(bytes);
  if (!expectedHex) return actual;
  const normalized = String(expectedHex).toLowerCase();
  if (!SHA256_RE.test(normalized)) {
    throw new Error("Expected SHA-256 digest must be 64 lowercase hex characters");
  }
  if (actual !== normalized) {
    throw new Error(`SHA-256 mismatch: expected ${normalized}, got ${actual}`);
  }
  return actual;
}

function hasMagic(bytes: Uint8Array | null, magic: Uint8Array): boolean {
  if (!bytes || bytes.byteLength < magic.byteLength) return false;
  for (let i = 0; i < magic.byteLength; i += 1) {
    if (bytes[i] !== magic[i]) return false;
  }
  return true;
}

function extOf(path: string): string {
  const lower = String(path || "").toLowerCase();
  const dot = lower.lastIndexOf(".");
  return dot >= 0 ? lower.slice(dot) : "";
}

export function sanitizeArchivePath(rawPath: string): string {
  if (typeof rawPath !== "string" || rawPath.length === 0) {
    throw new Error("Archive entry path must be a non-empty string");
  }
  if (rawPath.includes("\0")) {
    throw new Error("Archive entry path contains NUL byte");
  }
  if (rawPath.startsWith("/") || rawPath.startsWith("\\") || /^[A-Za-z]:/.test(rawPath)) {
    throw new Error(`Archive entry path must be relative: ${rawPath}`);
  }
  const parts = rawPath.replace(/\\/g, "/").split("/");
  const safeParts: string[] = [];
  for (const part of parts) {
    if (part === "" || part === ".") {
      throw new Error(`Archive entry path contains invalid segment: ${rawPath}`);
    }
    if (part === "..") {
      throw new Error(`Archive entry path escapes mount root: ${rawPath}`);
    }
    safeParts.push(part);
  }
  return safeParts.join("/");
}

export function detectArchiveFormat(
  name: string,
  bytes: BinaryInput | null,
  explicitFormat: DiscFormat | string = "auto",
): DiscFormat {
  const explicit = String(explicitFormat || "auto").toLowerCase();
  if (!ALLOWED_FORMATS.has(explicit as DiscFormat)) {
    throw new Error(`Unsupported disc format: ${explicit}`);
  }
  if (explicit !== "auto") return explicit as DiscFormat;
  const view = bytes ? toUint8(bytes) : null;
  if (view && hasMagic(view, SEVEN_ZIP_MAGIC)) return "7z";
  if (
    view &&
    view.byteLength >= 4 &&
    view[0] === 0x50 &&
    view[1] === 0x4b &&
    (view[2] === 0x03 || view[2] === 0x05) &&
    (view[3] === 0x04 || view[3] === 0x06)
  ) {
    return "zip";
  }
  const ext = extOf(name);
  if (ext === ".7z") return "7z";
  if (ext === ".zip") return "zip";
  if (ext === ".cue") return "cue";
  if (ext === ".bfs") return "bfs";
  if (ext === ".json") return "manifest";
  return "iso";
}

async function inflateRaw(compressed: Uint8Array): Promise<Uint8Array> {
  if (typeof DecompressionStream !== "function") {
    throw new Error("DecompressionStream('deflate-raw') is unavailable in this runtime");
  }
  const stream = new DecompressionStream("deflate-raw");
  const writer = stream.writable.getWriter();
  await writer.write(new Uint8Array(toArrayBufferCopy(compressed)));
  await writer.close();
  return new Uint8Array(await new Response(stream.readable).arrayBuffer());
}

function findZipEOCD(view: DataView, length: number): number {
  const minOffset = Math.max(0, length - 65557);
  for (let offset = length - 22; offset >= minOffset; offset -= 1) {
    if (view.getUint32(offset, true) === ZIP_EOCD_SIG) return offset;
  }
  return -1;
}

export async function extractZipEntries(rawBytes: BinaryInput): Promise<ArchiveEntry[]> {
  const bytes = toUint8(rawBytes);
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const eocd = findZipEOCD(view, bytes.byteLength);
  if (eocd < 0) {
    throw new Error("Invalid ZIP archive: end of central directory not found");
  }
  const entryCount = view.getUint16(eocd + 10, true);
  let cdOffset = view.getUint32(eocd + 16, true);
  const decoder = new TextDecoder();
  const entries: ArchiveEntry[] = [];

  for (let i = 0; i < entryCount; i += 1) {
    if (cdOffset + 46 > bytes.byteLength || view.getUint32(cdOffset, true) !== ZIP_CENTRAL_SIG) {
      throw new Error("Invalid ZIP archive: corrupt central directory entry");
    }
    const method = view.getUint16(cdOffset + 10, true);
    const compressedSize = view.getUint32(cdOffset + 20, true);
    const nameLen = view.getUint16(cdOffset + 28, true);
    const extraLen = view.getUint16(cdOffset + 30, true);
    const commentLen = view.getUint16(cdOffset + 32, true);
    const localOffset = view.getUint32(cdOffset + 42, true);
    const rawName = decoder.decode(bytes.subarray(cdOffset + 46, cdOffset + 46 + nameLen));
    cdOffset += 46 + nameLen + extraLen + commentLen;

    if (rawName.endsWith("/")) continue;
    const safePath = sanitizeArchivePath(rawName);
    if (localOffset + 30 > bytes.byteLength || view.getUint32(localOffset, true) !== ZIP_LOCAL_SIG) {
      throw new Error(`Invalid ZIP archive: corrupt local file header for ${safePath}`);
    }
    const localNameLen = view.getUint16(localOffset + 26, true);
    const localExtraLen = view.getUint16(localOffset + 28, true);
    const dataStart = localOffset + 30 + localNameLen + localExtraLen;
    const dataEnd = dataStart + compressedSize;
    if (dataEnd > bytes.byteLength) {
      throw new Error(`Invalid ZIP archive: truncated payload for ${safePath}`);
    }
    const payload = bytes.subarray(dataStart, dataEnd);
    let data: Uint8Array;
    if (method === 0) {
      data = new Uint8Array(payload);
    } else if (method === 8) {
      data = await inflateRaw(payload);
    } else {
      throw new Error(`Unsupported ZIP compression method ${method} for ${safePath}`);
    }
    entries.push({ path: safePath, data });
  }
  return entries;
}

function readVFSRecursive(fs: ArchiveVFS, dir: string, baseDir: string): ArchiveEntry[] {
  const out: ArchiveEntry[] = [];
  for (const name of fs.readdir(dir)) {
    if (name === "." || name === "..") continue;
    const full = dir === "/" ? `/${name}` : `${dir}/${name}`;
    const stat = fs.stat(full);
    const isDir = fs.isDir ? fs.isDir(stat.mode) : Boolean(stat.isDir);
    if (isDir) {
      out.push(...readVFSRecursive(fs, full, baseDir));
    } else {
      const rel = full.slice(baseDir.length).replace(/^\/+/, "");
      out.push({ path: sanitizeArchivePath(rel), data: toUint8(fs.readFile(full)) });
    }
  }
  return out;
}

async function defaultLoad7zWasm(extractorWasmUrl: string): Promise<SevenZipAdapter> {
  assertSafeUrl(extractorWasmUrl, "extractor_wasm_url");
  let mod: Record<string, unknown> | null = null;
  try {
    mod = (await import(extractorWasmUrl)) as Record<string, unknown>;
  } catch {
    if (typeof document === "undefined") {
      throw new Error(`Failed to import 7z-wasm module: ${extractorWasmUrl}`);
    }
  }
  if (mod) {
    if (typeof mod.extract === "function") return mod as unknown as SevenZipAdapter;
    const factory = mod.default ?? mod.SevenZip;
    if (typeof factory === "function") {
      return { createModule: factory as () => Promise<SevenZipModuleLike> };
    }
  }
  if (typeof document !== "undefined") {
    await new Promise<void>((resolve, reject) => {
      const script = document.createElement("script");
      script.src = extractorWasmUrl;
      script.async = true;
      script.onload = () => resolve();
      script.onerror = () => reject(new Error(`Failed to load 7z-wasm script: ${extractorWasmUrl}`));
      document.head.appendChild(script);
    });
    const sevenZip = (globalThis as GlobalWithSevenZip).SevenZip;
    if (typeof sevenZip === "function") {
      return { createModule: sevenZip };
    }
  }
  throw new Error(`7z-wasm loader at ${extractorWasmUrl} did not expose extract() or SevenZip()`);
}

export async function extract7zEntries(
  rawBytes: BinaryInput,
  options: Extract7zOptions = {},
): Promise<ArchiveEntry[]> {
  const bytes = toUint8(rawBytes);
  if (!hasMagic(bytes, SEVEN_ZIP_MAGIC)) {
    throw new Error("Invalid 7z archive: missing 7z signature header");
  }

  let adapter: SevenZipAdapter | null = options.adapter ?? null;
  if (!adapter && options.extractorWasmUrl) {
    const loader = options.load7zWasm ?? defaultLoad7zWasm;
    adapter = await loader(options.extractorWasmUrl);
  }
  const globalSevenZip = (globalThis as GlobalWithSevenZip).SevenZip;
  if (!adapter && typeof globalSevenZip === "function") {
    adapter = { createModule: globalSevenZip };
  }
  if (!adapter) {
    throw new Error(
      "No 7z extractor available. Configure extractor_wasm_url or supply a 7z-wasm adapter.",
    );
  }

  let rawEntries: Iterable<{ path: string; data: BinaryInput }> | Map<string, BinaryInput>;
  if (typeof adapter.extract === "function") {
    rawEntries = await adapter.extract(bytes, { onProgress: options.onProgress });
  } else if (typeof adapter.createModule === "function") {
    const mod = await adapter.createModule();
    const inPath = "/in.7z";
    const outDir = "/out";
    if (!mod.FS.analyzePath?.(outDir).exists) mod.FS.mkdir(outDir);
    mod.FS.writeFile(inPath, bytes);
    const rc = mod.callMain(["x", inPath, `-o${outDir}`, "-y"]);
    if (typeof rc === "number" && rc !== 0) {
      throw new Error(`7z-wasm extraction failed with exit code ${rc}`);
    }
    rawEntries = readVFSRecursive(mod.FS, outDir, outDir);
  } else {
    throw new Error("Invalid 7z adapter: expected extract() or createModule()");
  }

  const iterable =
    rawEntries instanceof Map
      ? Array.from(rawEntries.entries()).map(([path, data]) => ({ path, data }))
      : Array.from(rawEntries || []);
  return iterable.map((item) => ({
    path: sanitizeArchivePath(item.path),
    data: toUint8(item.data),
  }));
}

interface SerializedBundleMeta {
  path: string;
  offset: number;
  length: number;
}

function serializeEntriesBundle(entries: ArchiveEntry[]): Uint8Array {
  const encoder = new TextEncoder();
  let totalData = 0;
  const meta: SerializedBundleMeta[] = [];
  for (const entry of entries) {
    meta.push({ path: entry.path, offset: totalData, length: entry.data.byteLength });
    totalData += entry.data.byteLength;
  }
  const header = encoder.encode(JSON.stringify(meta));
  const out = new Uint8Array(4 + header.byteLength + totalData);
  new DataView(out.buffer).setUint32(0, header.byteLength, true);
  out.set(header, 4);
  let cursor = 4 + header.byteLength;
  for (const entry of entries) {
    out.set(entry.data, cursor);
    cursor += entry.data.byteLength;
  }
  return out;
}

function deserializeEntriesBundle(bundleBytes: BinaryInput): ArchiveEntry[] {
  const bytes = toUint8(bundleBytes);
  if (bytes.byteLength < 4) throw new Error("Corrupt extracted cache bundle");
  const headerLen = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(0, true);
  if (4 + headerLen > bytes.byteLength) throw new Error("Truncated extracted cache bundle header");
  const meta = JSON.parse(new TextDecoder().decode(bytes.subarray(4, 4 + headerLen))) as SerializedBundleMeta[];
  const dataBase = 4 + headerLen;
  return meta.map((item) => {
    const start = dataBase + item.offset;
    const end = start + item.length;
    if (end > bytes.byteLength) throw new Error(`Truncated extracted cache entry: ${item.path}`);
    return { path: sanitizeArchivePath(item.path), data: new Uint8Array(bytes.subarray(start, end)) };
  });
}

function openIDB(): Promise<IDBDatabase | null> {
  return new Promise((resolve, reject) => {
    if (typeof globalThis.indexedDB === "undefined") {
      resolve(null);
      return;
    }
    const req = globalThis.indexedDB.open(IDB_NAME, 1);
    req.onupgradeneeded = () => {
      if (!req.result.objectStoreNames.contains(IDB_STORE)) {
        req.result.createObjectStore(IDB_STORE);
      }
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function getOpfsRoot(): Promise<OpfsDirectoryHandleLike | null> {
  const nav = globalThis.navigator as { storage?: { getDirectory?: () => Promise<OpfsDirectoryHandleLike> } } | undefined;
  if (!nav?.storage?.getDirectory) return null;
  return nav.storage.getDirectory();
}

async function readExtractedCache(
  key: string,
  cacheMode: CacheMode,
  cacheStore: ExtractedCacheStore | null,
): Promise<ArchiveEntry[] | null> {
  if (cacheStore && typeof cacheStore.get === "function") {
    const raw = await cacheStore.get(key);
    return raw ? deserializeEntriesBundle(raw) : null;
  }
  if (cacheMode === "none") return null;
  if (cacheMode === "opfs") {
    const rootDir = await getOpfsRoot();
    if (!rootDir) return null;
    try {
      const dir = await rootDir.getDirectoryHandle(OPFS_DIR_NAME, { create: false });
      const fh = await dir.getFileHandle(key, { create: false });
      return deserializeEntriesBundle(await (await fh.getFile()).arrayBuffer());
    } catch {
      return null;
    }
  }
  if (cacheMode === "cache-api" && typeof globalThis.caches !== "undefined") {
    const cache = await globalThis.caches.open(CACHE_API_NAME);
    const hit = await cache.match(`https://cache.invalid/${key}`);
    return hit ? deserializeEntriesBundle(await hit.arrayBuffer()) : null;
  }
  if (cacheMode === "indexeddb") {
    const db = await openIDB();
    if (!db) return null;
    return new Promise((resolve) => {
      const tx = db.transaction(IDB_STORE, "readonly");
      const req = tx.objectStore(IDB_STORE).get(key);
      req.onsuccess = () => resolve(req.result ? deserializeEntriesBundle(req.result as BinaryInput) : null);
      req.onerror = () => resolve(null);
    });
  }
  return null;
}

async function writeExtractedCache(
  key: string,
  entries: ArchiveEntry[],
  cacheMode: CacheMode,
  cacheStore: ExtractedCacheStore | null,
): Promise<void> {
  const bundle = serializeEntriesBundle(entries);
  if (cacheStore && typeof cacheStore.put === "function") {
    await cacheStore.put(key, bundle);
    return;
  }
  if (cacheMode === "none") return;
  if (cacheMode === "opfs") {
    const rootDir = await getOpfsRoot();
    if (!rootDir) return;
    try {
      const dir = await rootDir.getDirectoryHandle(OPFS_DIR_NAME, { create: true });
      const fh = await dir.getFileHandle(key, { create: true });
      const writable = await fh.createWritable();
      await writable.write(bundle);
      await writable.close();
    } catch {
      // Ignore OPFS write failures.
    }
    return;
  }
  if (cacheMode === "cache-api" && typeof globalThis.caches !== "undefined") {
    const cache = await globalThis.caches.open(CACHE_API_NAME);
    await cache.put(`https://cache.invalid/${key}`, new Response(toArrayBufferCopy(bundle)));
    return;
  }
  if (cacheMode === "indexeddb") {
    const db = await openIDB();
    if (!db) return;
    await new Promise<void>((resolve) => {
      const tx = db.transaction(IDB_STORE, "readwrite");
      tx.objectStore(IDB_STORE).put(bundle, key);
      tx.oncomplete = () => resolve();
      tx.onerror = () => resolve();
    });
  }
}

function ensureVFSDir(fs: ArchiveVFS, dirPath: string): void {
  if (typeof fs.mkdirTree === "function") {
    fs.mkdirTree(dirPath);
    return;
  }
  const parts = dirPath.split("/").filter(Boolean);
  let cur = "";
  for (const part of parts) {
    cur += `/${part}`;
    if (!fs.analyzePath?.(cur).exists) fs.mkdir(cur);
  }
}

function dirname(path: string): string {
  const idx = path.lastIndexOf("/");
  return idx > 0 ? path.slice(0, idx) : "";
}

export function stageEntriesToVFS(
  fs: ArchiveVFS,
  entries: ArchiveEntry[],
  mountRoot = "/disc",
): { stagedFiles: StagedFile[]; totalBytes: number } {
  const rootDir = mountRoot.replace(/\/+$/, "") || "/disc";
  ensureVFSDir(fs, rootDir);
  const stagedFiles: StagedFile[] = [];
  let totalBytes = 0;

  for (const entry of entries) {
    const safeRel = sanitizeArchivePath(entry.path);
    const target = `${rootDir}/${safeRel}`;
    const parent = dirname(target);
    if (parent) ensureVFSDir(fs, parent);
    const data = toUint8(entry.data);
    fs.writeFile(target, data);
    stagedFiles.push({ rel: safeRel, path: target, bytes: data.byteLength });
    totalBytes += data.byteLength;
  }
  return { stagedFiles, totalBytes };
}

interface ParsedCueLineRef {
  lineIndex: number;
  prefix: string;
  refName: string;
  suffix: string;
}

function parseCueFileLines(text: string): { lines: string[]; refs: ParsedCueLineRef[] } {
  const refs: ParsedCueLineRef[] = [];
  const lines = String(text).split(/\r?\n/);
  for (let i = 0; i < lines.length; i += 1) {
    const match = (lines[i] ?? "").match(/^(\s*FILE\s+)(?:"([^"]+)"|(\S+))(\s+.+)$/i);
    if (match) {
      refs.push({
        lineIndex: i,
        prefix: match[1] ?? "",
        refName: match[2] ?? match[3] ?? "",
        suffix: match[4] ?? "",
      });
    }
  }
  return { lines, refs };
}

export function parseCueReferences(cueText: string): CueReference[] {
  return parseCueFileLines(cueText).refs.map((ref) => ({
    name: ref.refName,
    type: ref.suffix.trim(),
  }));
}

function commonWrapperRoot(sortedFiles: StagedFile[], rootDir: string): string {
  const first = sortedFiles[0];
  if (!first) return rootDir;
  const firstParts = first.rel.split("/");
  if (firstParts.length < 2) return rootDir;
  const prefix = `${firstParts[0]}/`;
  const allWrapped = sortedFiles.every((f) => f.rel.startsWith(prefix));
  return allWrapped ? `${rootDir}/${firstParts[0]}` : rootDir;
}

function looksLikeExtractedFolder(sortedFiles: StagedFile[]): boolean {
  return sortedFiles.some((f) => {
    const lower = f.rel.toLowerCase();
    const base = lower.slice(lower.lastIndexOf("/") + 1);
    return (
      extOf(base) === ".emi" ||
      lower.startsWith("bin/") ||
      lower.includes("/bin/") ||
      PS1_EXE_RE.test(base) ||
      base === "pack.toml" ||
      base === "data.luau"
    );
  });
}

function findCaseInsensitiveMatch(
  targetRel: string,
  byLowerRel: Map<string, StagedFile>,
  byLowerBase: Map<string, StagedFile>,
): StagedFile | null {
  const clean = targetRel.replace(/\\/g, "/").replace(/^\.\//, "");
  const exact = byLowerRel.get(clean.toLowerCase());
  if (exact) return exact;
  const base = clean.slice(clean.lastIndexOf("/") + 1).toLowerCase();
  return byLowerBase.get(base) ?? null;
}

export function resolveDiscMount(
  fs: ArchiveVFS,
  stagedFiles: StagedFile[],
  options: ResolveDiscMountOptions = {},
): DiscMountResult {
  const rootDir = (options.mountRoot || "/disc").replace(/\/+$/, "") || "/disc";
  const sorted = [...stagedFiles].sort((a, b) => {
    const da = a.rel.split("/").length;
    const db = b.rel.split("/").length;
    return da !== db ? da - db : a.rel.localeCompare(b.rel);
  });

  const byLowerRel = new Map<string, StagedFile>();
  const byLowerBase = new Map<string, StagedFile>();
  let totalBytes = 0;
  for (const file of sorted) {
    byLowerRel.set(file.rel.toLowerCase(), file);
    const base = file.rel.slice(file.rel.lastIndexOf("/") + 1).toLowerCase();
    if (!byLowerBase.has(base)) byLowerBase.set(base, file);
    totalBytes += file.bytes;
  }

  const fileCount = sorted.length;
  const bfsCandidate = sorted.find((f) => extOf(f.rel) === ".bfs") ?? null;
  const bfsPath = bfsCandidate ? bfsCandidate.path : null;

  let cueFile: StagedFile | null = null;
  if (options.entryCue) {
    const safeCue = sanitizeArchivePath(options.entryCue);
    cueFile = findCaseInsensitiveMatch(safeCue, byLowerRel, byLowerBase);
    if (!cueFile) throw new Error(`Configured entry_cue not found in archive: ${safeCue}`);
  } else {
    cueFile = sorted.find((f) => extOf(f.rel) === ".cue") ?? null;
  }

  if (cueFile) {
    const cueText = new TextDecoder().decode(toUint8(fs.readFile(cueFile.path)));
    const { lines, refs } = parseCueFileLines(cueText);
    const cueDirRel = dirname(cueFile.rel);
    const tracks: ResolvedTrack[] = [];
    let changed = false;

    for (const ref of refs) {
      const relCandidate = cueDirRel ? `${cueDirRel}/${ref.refName}` : ref.refName;
      const matched =
        findCaseInsensitiveMatch(relCandidate, byLowerRel, byLowerBase) ||
        findCaseInsensitiveMatch(ref.refName, byLowerRel, byLowerBase);
      if (!matched) throw new Error(`CUE track not found: ${ref.refName}`);
      const expectedFile =
        cueDirRel && matched.rel.startsWith(`${cueDirRel}/`)
          ? matched.rel.slice(cueDirRel.length + 1)
          : matched.rel;
      if (expectedFile !== ref.refName) {
        lines[ref.lineIndex] = `${ref.prefix}"${expectedFile}"${ref.suffix}`;
        changed = true;
      }
      tracks.push({ name: expectedFile, path: matched.path, type: ref.suffix.trim(), bytes: matched.bytes });
    }
    if (changed) fs.writeFile(cueFile.path, new TextEncoder().encode(lines.join("\n")));
    const cueDir = dirname(cueFile.path) || rootDir;
    return { kind: "cue", cuePath: cueFile.path, bfsPath, folderPath: cueDir, tracks, fileCount, totalBytes };
  }

  const rawTrack = sorted.find((f) => {
    const ext = extOf(f.rel);
    return ext !== ".bfs" && TRACK_EXTS.has(ext);
  });
  if (rawTrack) {
    const synthPath = `${rootDir}/auto.cue`;
    const cueBody = `FILE "${rawTrack.rel}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n`;
    fs.writeFile(synthPath, new TextEncoder().encode(cueBody));
    return {
      kind: "cue",
      cuePath: synthPath,
      bfsPath,
      folderPath: rootDir,
      tracks: [{ name: rawTrack.rel, path: rawTrack.path, type: "BINARY", bytes: rawTrack.bytes }],
      fileCount,
      totalBytes,
    };
  }

  if (bfsPath && bfsCandidate) {
    return {
      kind: "bfs",
      cuePath: null,
      bfsPath,
      folderPath: dirname(bfsPath) || rootDir,
      tracks: [{ name: bfsCandidate.rel, path: bfsPath, type: "BFS", bytes: bfsCandidate.bytes }],
      fileCount,
      totalBytes,
    };
  }

  if (looksLikeExtractedFolder(sorted)) {
    return {
      kind: "folder",
      cuePath: null,
      bfsPath: null,
      folderPath: commonWrapperRoot(sorted, rootDir),
      tracks: [],
      fileCount,
      totalBytes,
    };
  }

  throw new Error("No mountable .cue, .bin, .iso, .img, .bfs, or extracted disc/pack folder found in source");
}

function urlBasename(url: string, fallback = "disc.bin"): string {
  const clean = (String(url || "").split("?")[0] ?? "").split("#")[0] ?? "";
  const base = clean.slice(clean.lastIndexOf("/") + 1);
  return base || fallback;
}

function normalizeBaseUrl(rawUrl: string): string {
  if (/^https?:\/\//i.test(rawUrl)) return rawUrl;
  const origin = globalThis.location?.href || "http://localhost/";
  return new URL(rawUrl, origin).href;
}

function resolveSiblingUrl(baseUrl: string, relPath: string): string {
  const safe = sanitizeArchivePath(relPath);
  if (/^https?:\/\//i.test(baseUrl)) {
    return new URL(safe, baseUrl).href;
  }
  const normalizedBase = normalizeBaseUrl(baseUrl);
  const resolved = new URL(safe, normalizedBase).href;
  assertSafeUrl(resolved, "resolved url");
  return resolved;
}

export async function fetchDiscSourceFromUrl({
  url,
  format = "auto",
  sha256 = "",
  entryCue = "",
  extractorWasmUrl = "",
  cacheMode = "indexeddb",
  fetchImpl = globalThis.fetch,
  cachesImpl = globalThis.caches as CacheStorageLike | undefined,
  cacheStore = null,
  adapter = null,
  load7zWasm = null,
  fs,
  mountRoot = "/disc",
  onProgress = null,
}: FetchDiscSourceOptions): Promise<MountedDiscResult> {
  assertSafeUrl(url, "disc.url");
  const name = urlBasename(url);
  const firstRes = await fetchWithProgressAndCache({
    url,
    expectedSha256: sha256 || null,
    cacheMode,
    fetchImpl,
    cachesImpl,
    onProgress: onProgress ? (loaded, total) => onProgress(name, loaded, total) : null,
  });
  const resolvedFormat = detectArchiveFormat(name, firstRes.bytes, format);

  if (resolvedFormat === "cue") {
    const cueName = sanitizeArchivePath(name);
    const cueText = new TextDecoder().decode(firstRes.bytes);
    const refs = parseCueReferences(cueText);
    const entries: ArchiveEntry[] = [{ path: cueName, data: firstRes.bytes }];
    for (const ref of refs) {
      const trackRel = sanitizeArchivePath(ref.name);
      const trackUrl = resolveSiblingUrl(url, trackRel);
      const trackRes = await fetchWithProgressAndCache({
        url: trackUrl,
        expectedSha256: null,
        cacheMode,
        fetchImpl,
        cachesImpl,
        onProgress: onProgress ? (loaded, total) => onProgress(trackRel, loaded, total) : null,
      });
      entries.push({ path: trackRel, data: trackRes.bytes });
    }
    const { stagedFiles } = stageEntriesToVFS(fs, entries, mountRoot);
    const resolved = resolveDiscMount(fs, stagedFiles, { mountRoot, entryCue: entryCue || cueName });
    return {
      ...resolved,
      format: "cue",
      sha256: await verifySHA256(firstRes.bytes, sha256),
      fromExtractedCache: false,
      stagedFiles,
    };
  }

  if (resolvedFormat === "manifest") {
    const parsed = JSON.parse(new TextDecoder().decode(firstRes.bytes)) as
      | Array<string | { path: string; sha256?: string }>
      | { base?: string; files?: Array<string | { path: string; sha256?: string }> };
    const fileList = Array.isArray(parsed) ? parsed : parsed?.files;
    if (!Array.isArray(fileList) || fileList.length === 0) {
      throw new Error("Folder manifest JSON must contain a non-empty 'files' array");
    }
    const rawBase = !Array.isArray(parsed) && typeof parsed.base === "string" && parsed.base
      ? parsed.base
      : url;
    const baseHref = normalizeBaseUrl(rawBase.endsWith("/") || rawBase === url ? rawBase : `${rawBase}/`);
    const entries: ArchiveEntry[] = [];
    for (const item of fileList) {
      const rawPath = typeof item === "string" ? item : item?.path;
      const itemSha = typeof item === "object" && item ? (item.sha256 ?? null) : null;
      const safeRel = sanitizeArchivePath(rawPath);
      const fileUrl = new URL(safeRel, baseHref).href;
      assertSafeUrl(fileUrl, `manifest entry ${safeRel}`);
      const fileRes = await fetchWithProgressAndCache({
        url: fileUrl,
        expectedSha256: itemSha,
        cacheMode,
        fetchImpl,
        cachesImpl,
        onProgress: onProgress ? (loaded, total) => onProgress(safeRel, loaded, total) : null,
      });
      entries.push({ path: safeRel, data: fileRes.bytes });
    }
    const { stagedFiles } = stageEntriesToVFS(fs, entries, mountRoot);
    const resolved = resolveDiscMount(fs, stagedFiles, { mountRoot, entryCue });
    return {
      ...resolved,
      format: "manifest",
      sha256: await verifySHA256(firstRes.bytes, sha256),
      fromExtractedCache: false,
      stagedFiles,
    };
  }

  return extractAndMountDisc({
    bytes: firstRes.bytes,
    name,
    format: resolvedFormat,
    sha256,
    entryCue,
    extractorWasmUrl,
    cacheMode,
    cacheStore,
    adapter,
    load7zWasm,
    fs,
    mountRoot,
    onProgress: onProgress ? (loaded, total) => onProgress(`extract:${name}`, loaded, total) : null,
  });
}

export async function collectEntriesFromFiles(
  fileList: ArrayLike<PickedFileLike> | Iterable<PickedFileLike> | null | undefined,
): Promise<ArchiveEntry[]> {
  const entries: ArchiveEntry[] = [];
  for (const file of Array.from(fileList || [])) {
    const rawRel = file.webkitRelativePath && file.webkitRelativePath.length > 0
      ? file.webkitRelativePath
      : file.name;
    const data = new Uint8Array(await file.arrayBuffer());
    entries.push({ path: sanitizeArchivePath(rawRel), data });
  }
  return entries;
}

function readDirectoryBatch(
  reader: NonNullable<ReturnType<NonNullable<FileSystemEntryLike["createReader"]>>>,
): Promise<FileSystemEntryLike[]> {
  return new Promise((resolve, reject) => {
    reader.readEntries(resolve, reject);
  });
}

function readFileEntry(entry: FileSystemEntryLike): Promise<PickedFileLike> {
  return new Promise((resolve, reject) => {
    if (!entry.file) {
      reject(new Error(`File entry '${entry.name}' cannot be read`));
      return;
    }
    entry.file(resolve, reject);
  });
}

async function walkFileSystemEntry(
  entry: FileSystemEntryLike,
  prefix: string,
  out: ArchiveEntry[],
): Promise<void> {
  const rel = prefix ? `${prefix}/${entry.name}` : entry.name;
  if (entry.isFile) {
    const file = await readFileEntry(entry);
    out.push({ path: sanitizeArchivePath(rel), data: new Uint8Array(await file.arrayBuffer()) });
    return;
  }
  if (entry.isDirectory && entry.createReader) {
    const reader = entry.createReader();
    while (true) {
      const batch = await readDirectoryBatch(reader);
      if (!batch.length) break;
      for (const child of batch) {
        await walkFileSystemEntry(child, rel, out);
      }
    }
  }
}

export async function collectEntriesFromDataTransfer(
  dataTransfer: DataTransferLike | null | undefined,
): Promise<ArchiveEntry[]> {
  if (!dataTransfer) return [];
  const items = Array.from(dataTransfer.items || []);
  const entries: ArchiveEntry[] = [];
  let usedEntryApi = false;
  for (const item of items) {
    const fsEntry = typeof item.webkitGetAsEntry === "function" ? item.webkitGetAsEntry() : null;
    if (fsEntry) {
      usedEntryApi = true;
      await walkFileSystemEntry(fsEntry, "", entries);
    }
  }
  if (usedEntryApi) return entries;
  return collectEntriesFromFiles(dataTransfer.files);
}

export async function extractAndMountDisc({
  bytes,
  name = "disc.bin",
  format = "auto",
  sha256 = "",
  entryCue = "",
  extractorWasmUrl = "",
  cacheMode = "indexeddb",
  cacheStore = null,
  adapter = null,
  load7zWasm = null,
  fs,
  mountRoot = "/disc",
  onProgress = null,
}: ExtractAndMountOptions): Promise<MountedDiscResult> {
  const input = toUint8(bytes);
  const resolvedFormat = detectArchiveFormat(name, input, format);
  const digest = await verifySHA256(input, sha256);
  const cacheKey = `extracted-${digest}`;

  let entries: ArchiveEntry[] | null = null;
  let fromExtractedCache = false;
  if (resolvedFormat === "7z" || resolvedFormat === "zip") {
    entries = await readExtractedCache(cacheKey, cacheMode, cacheStore);
    if (entries) {
      fromExtractedCache = true;
    } else {
      entries =
        resolvedFormat === "7z"
          ? await extract7zEntries(input, { adapter, extractorWasmUrl, load7zWasm, onProgress })
          : await extractZipEntries(input);
      await writeExtractedCache(cacheKey, entries, cacheMode, cacheStore);
    }
  } else {
    entries = [{ path: sanitizeArchivePath(name), data: input }];
  }

  const { stagedFiles } = stageEntriesToVFS(fs, entries, mountRoot);
  const resolved = resolveDiscMount(fs, stagedFiles, { mountRoot, entryCue });
  return {
    ...resolved,
    format: resolvedFormat,
    sha256: digest,
    fromExtractedCache,
    stagedFiles,
  };
}
