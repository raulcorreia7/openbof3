// Shared OPFS disc cache (bof3-disc-cache/v1/) and auto-resume preferences.
import { sanitizeArchivePath, type ArchiveEntry, type PickedFileLike } from "./archive_extractor.ts";

export const OPFS_CACHE_ROOT = "bof3-disc-cache";
export const OPFS_CACHE_VERSION_DIR = "v1";
export const OPFS_FILES_DIR = "files";
export const OPFS_MANIFEST_FILE = "manifest.json";

export const PREF_REMEMBER_DISC_KEY = "openbof:remember-disc";
export const PREF_AUTO_LAUNCH_KEY = "openbof:auto-launch-cached";

export type CachedDiscKind = "image" | "folder";

export interface CachedDiscFileEntry {
  path: string;
  size: number;
}

export interface CachedDiscManifest {
  version: 1;
  name: string;
  kind: CachedDiscKind;
  entryPath: string;
  totalBytes: number;
  savedAt: number;
  files: CachedDiscFileEntry[];
}

export interface DiscCachePreferences {
  rememberDisc: boolean;
  autoLaunchCached: boolean;
}

export interface StorageQuotaInfo {
  usage: number | null;
  quota: number | null;
  persisted: boolean | null;
}

export interface OpfsWritableLike {
  write(data: Uint8Array | ArrayBuffer | string): Promise<void>;
  close(): Promise<void>;
}

export interface OpfsFileHandleLike {
  readonly kind: "file";
  readonly name: string;
  getFile(): Promise<PickedFileLike>;
  createWritable(): Promise<OpfsWritableLike>;
}

export interface OpfsDirectoryHandleLike {
  readonly kind: "directory";
  readonly name: string;
  getDirectoryHandle(name: string, options?: { create?: boolean }): Promise<OpfsDirectoryHandleLike>;
  getFileHandle(name: string, options?: { create?: boolean }): Promise<OpfsFileHandleLike>;
  removeEntry(name: string, options?: { recursive?: boolean }): Promise<void>;
}

export interface StorageManagerLike {
  getDirectory?: () => Promise<OpfsDirectoryHandleLike>;
  persist?: () => Promise<boolean>;
  persisted?: () => Promise<boolean>;
  estimate?: () => Promise<{ usage?: number; quota?: number }>;
}

export interface KeyValueStorageLike {
  getItem(key: string): string | null;
  setItem(key: string, value: string): void;
}

export interface SaveOpfsDiscOptions {
  name: string;
  kind: CachedDiscKind;
  entryPath: string;
  entries: readonly ArchiveEntry[];
  storage?: StorageManagerLike | null;
  onProgress?: (loaded: number, total: number) => void;
}

function resolveStorageManager(storage?: StorageManagerLike | null): StorageManagerLike | null {
  if (storage !== undefined) return storage;
  if (typeof navigator === "undefined" || !navigator.storage) return null;
  return navigator.storage as unknown as StorageManagerLike;
}

function resolveKeyValueStorage(kv?: KeyValueStorageLike | null): KeyValueStorageLike | null {
  if (kv !== undefined) return kv;
  try {
    return typeof localStorage !== "undefined" ? localStorage : null;
  } catch {
    return null;
  }
}

async function resolveOpfsRoot(storage?: StorageManagerLike | null): Promise<OpfsDirectoryHandleLike | null> {
  const mgr = resolveStorageManager(storage);
  if (!mgr || typeof mgr.getDirectory !== "function") return null;
  try {
    return await mgr.getDirectory();
  } catch {
    return null;
  }
}

function parseBoolPref(raw: string | null, fallback: boolean): boolean {
  if (raw === null) return fallback;
  const lowered = raw.trim().toLowerCase();
  if (lowered === "false" || lowered === "0") return false;
  if (lowered === "true" || lowered === "1") return true;
  return fallback;
}

export function loadDiscCachePreferences(kv?: KeyValueStorageLike | null): DiscCachePreferences {
  const store = resolveKeyValueStorage(kv);
  if (!store) return { rememberDisc: true, autoLaunchCached: true };
  try {
    return {
      rememberDisc: parseBoolPref(store.getItem(PREF_REMEMBER_DISC_KEY), true),
      autoLaunchCached: parseBoolPref(store.getItem(PREF_AUTO_LAUNCH_KEY), true),
    };
  } catch {
    return { rememberDisc: true, autoLaunchCached: true };
  }
}

export function saveDiscCachePreferences(prefs: DiscCachePreferences, kv?: KeyValueStorageLike | null): void {
  const store = resolveKeyValueStorage(kv);
  if (!store) return;
  try {
    store.setItem(PREF_REMEMBER_DISC_KEY, prefs.rememberDisc ? "true" : "false");
    store.setItem(PREF_AUTO_LAUNCH_KEY, prefs.autoLaunchCached ? "true" : "false");
  } catch {
    // Ignore storage quota or private-mode errors.
  }
}

function isNonNegNumber(value: unknown): value is number {
  return typeof value === "number" && Number.isFinite(value) && value >= 0;
}

function validateFileEntry(raw: unknown): CachedDiscFileEntry | null {
  if (!raw || typeof raw !== "object") return null;
  const item = raw as Record<string, unknown>;
  if (typeof item.path !== "string" || !isNonNegNumber(item.size)) return null;
  try {
    return { path: sanitizeArchivePath(item.path), size: item.size };
  } catch {
    return null;
  }
}

function hasValidManifestHeader(obj: Record<string, unknown>): boolean {
  const validKind = obj.kind === "image" || obj.kind === "folder";
  const validName = typeof obj.name === "string" && obj.name.trim().length > 0;
  const validSavedAt = typeof obj.savedAt === "number" && Number.isFinite(obj.savedAt);
  return (
    obj.version === 1 &&
    validName &&
    validKind &&
    typeof obj.entryPath === "string" &&
    isNonNegNumber(obj.totalBytes) &&
    validSavedAt
  );
}

export function validateCachedDiscManifest(raw: unknown): CachedDiscManifest | null {
  if (!raw || typeof raw !== "object") return null;
  const obj = raw as Record<string, unknown>;
  if (!hasValidManifestHeader(obj) || !Array.isArray(obj.files) || !obj.files.length) return null;

  const files: CachedDiscFileEntry[] = [];
  for (const rawItem of obj.files) {
    const valid = validateFileEntry(rawItem);
    if (!valid) return null;
    files.push(valid);
  }
  return {
    version: 1,
    name: obj.name as string,
    kind: obj.kind as CachedDiscKind,
    entryPath: obj.entryPath as string,
    totalBytes: obj.totalBytes as number,
    savedAt: obj.savedAt as number,
    files,
  };
}

async function openNestedFileHandle(
  baseDir: OpfsDirectoryHandleLike,
  relPath: string,
  create: boolean,
): Promise<OpfsFileHandleLike> {
  const safe = sanitizeArchivePath(relPath);
  const parts = safe.split("/");
  const fileName = parts.pop();
  if (!fileName) throw new Error(`Invalid cached file path: ${relPath}`);
  let dir = baseDir;
  for (const seg of parts) {
    dir = await dir.getDirectoryHandle(seg, { create });
  }
  return dir.getFileHandle(fileName, { create });
}

async function writeOpfsFile(handle: OpfsFileHandleLike, bytes: Uint8Array): Promise<void> {
  const writable = await handle.createWritable();
  await writable.write(bytes);
  await writable.close();
}

async function readOpfsFile(handle: OpfsFileHandleLike): Promise<Uint8Array> {
  const file = await handle.getFile();
  return new Uint8Array(await file.arrayBuffer());
}

async function readVerifiedOpfsFile(handle: OpfsFileHandleLike, expectedSize: number): Promise<Uint8Array | null> {
  const file = await handle.getFile();
  if (typeof file.size === "number" && file.size !== expectedSize) return null;
  const bytes = new Uint8Array(await file.arrayBuffer());
  if (bytes.byteLength !== expectedSize) return null;
  return bytes;
}

async function openOpfsDiscFileHandle(
  versionDir: OpfsDirectoryHandleLike,
  filesDir: OpfsDirectoryHandleLike | null,
  safePath: string,
): Promise<OpfsFileHandleLike | null> {
  if (filesDir) {
    try {
      return await openNestedFileHandle(filesDir, safePath, false);
    } catch {
      // Fall through to legacy flat v1/<path> layout.
    }
  }
  try {
    return await openNestedFileHandle(versionDir, safePath, false);
  } catch {
    return null;
  }
}

export async function forgetOpfsDiscCache(storage?: StorageManagerLike | null): Promise<boolean> {
  const root = await resolveOpfsRoot(storage);
  if (!root) return false;
  try {
    const cacheRoot = await root.getDirectoryHandle(OPFS_CACHE_ROOT, { create: false });
    await cacheRoot.removeEntry(OPFS_CACHE_VERSION_DIR, { recursive: true });
    return true;
  } catch {
    return true;
  }
}

export async function saveDiscToOpfsCache(options: SaveOpfsDiscOptions): Promise<CachedDiscManifest | null> {
  if (!options.entries.length) return null;
  const mgr = resolveStorageManager(options.storage);
  const root = await resolveOpfsRoot(mgr);
  if (!root) return null;

  try {
    await mgr?.persist?.();
  } catch {
    // Best-effort persistence request.
  }

  await forgetOpfsDiscCache(mgr);
  const cacheRoot = await root.getDirectoryHandle(OPFS_CACHE_ROOT, { create: true });
  const versionDir = await cacheRoot.getDirectoryHandle(OPFS_CACHE_VERSION_DIR, { create: true });
  const filesDir = await versionDir.getDirectoryHandle(OPFS_FILES_DIR, { create: true });

  const totalExpected = options.entries.reduce((sum, entry) => sum + entry.data.byteLength, 0);
  const files: CachedDiscFileEntry[] = [];
  let writtenBytes = 0;

  for (const entry of options.entries) {
    const safePath = sanitizeArchivePath(entry.path);
    const fileHandle = await openNestedFileHandle(filesDir, safePath, true);
    await writeOpfsFile(fileHandle, entry.data);
    writtenBytes += entry.data.byteLength;
    files.push({ path: safePath, size: entry.data.byteLength });
    options.onProgress?.(writtenBytes, totalExpected);
  }

  const manifest: CachedDiscManifest = {
    version: 1,
    name: options.name.trim() || "Cached disc",
    kind: options.kind,
    entryPath: options.entryPath,
    totalBytes: writtenBytes,
    savedAt: Date.now(),
    files,
  };
  const manifestHandle = await versionDir.getFileHandle(OPFS_MANIFEST_FILE, { create: true });
  await writeOpfsFile(manifestHandle, new TextEncoder().encode(JSON.stringify(manifest)));
  return manifest;
}

export async function probeOpfsDiscCache(storage?: StorageManagerLike | null): Promise<CachedDiscManifest | null> {
  const root = await resolveOpfsRoot(storage);
  if (!root) return null;
  try {
    const cacheRoot = await root.getDirectoryHandle(OPFS_CACHE_ROOT, { create: false });
    const versionDir = await cacheRoot.getDirectoryHandle(OPFS_CACHE_VERSION_DIR, { create: false });
    const manifestHandle = await versionDir.getFileHandle(OPFS_MANIFEST_FILE, { create: false });
    const rawText = new TextDecoder().decode(await readOpfsFile(manifestHandle));
    return validateCachedDiscManifest(JSON.parse(rawText));
  } catch {
    return null;
  }
}

export async function loadOpfsDiscEntries(
  manifest: CachedDiscManifest,
  storage?: StorageManagerLike | null,
): Promise<ArchiveEntry[] | null> {
  const root = await resolveOpfsRoot(storage);
  if (!root) return null;
  try {
    const cacheRoot = await root.getDirectoryHandle(OPFS_CACHE_ROOT, { create: false });
    const versionDir = await cacheRoot.getDirectoryHandle(OPFS_CACHE_VERSION_DIR, { create: false });
    let filesDir: OpfsDirectoryHandleLike | null = null;
    try {
      filesDir = await versionDir.getDirectoryHandle(OPFS_FILES_DIR, { create: false });
    } catch {
      filesDir = null;
    }
    const entries: ArchiveEntry[] = [];
    for (const fileInfo of manifest.files) {
      const safePath = sanitizeArchivePath(fileInfo.path);
      const handle = await openOpfsDiscFileHandle(versionDir, filesDir, safePath);
      if (!handle) return null;
      const bytes = await readVerifiedOpfsFile(handle, fileInfo.size);
      if (!bytes) return null;
      entries.push({ path: safePath, data: bytes });
    }
    return entries;
  } catch {
    return null;
  }
}

export async function queryStorageQuota(storage?: StorageManagerLike | null): Promise<StorageQuotaInfo> {
  const mgr = resolveStorageManager(storage);
  if (!mgr) return { usage: null, quota: null, persisted: null };
  let usage: number | null = null;
  let quota: number | null = null;
  let persisted: boolean | null = null;
  try {
    const est = await mgr.estimate?.();
    if (typeof est?.usage === "number" && Number.isFinite(est.usage)) usage = est.usage;
    if (typeof est?.quota === "number" && Number.isFinite(est.quota)) quota = est.quota;
  } catch {
    // Ignore unsupported estimate().
  }
  try {
    const p = await mgr.persisted?.();
    if (typeof p === "boolean") persisted = p;
  } catch {
    // Ignore unsupported persisted().
  }
  return { usage, quota, persisted };
}

export function formatByteSize(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 B";
  const units = ["B", "KB", "MB", "GB", "TB"] as const;
  let value = bytes;
  let idx = 0;
  while (value >= 1024 && idx < units.length - 1) {
    value /= 1024;
    idx += 1;
  }
  const decimals = idx === 0 ? 0 : value >= 100 ? 0 : 1;
  return `${value.toFixed(decimals)} ${units[idx]}`;
}

export function formatCacheQuotaBadge(manifest: CachedDiscManifest | null, quota: StorageQuotaInfo): string {
  if (manifest) {
    const sizeText = formatByteSize(manifest.totalBytes);
    if (quota.quota !== null && quota.quota > 0) {
      return `Cache: ${sizeText} / ${formatByteSize(quota.quota)}`;
    }
    return `Cache: ${sizeText}`;
  }
  if (quota.quota !== null && quota.quota > 0) {
    const used = quota.usage ?? 0;
    return `Cache: empty (${formatByteSize(Math.max(0, quota.quota - used))} free)`;
  }
  return "Cache: empty";
}
