// IndexedDB persistence for File System Access handles (one-click Resume of a local disc).
import { sanitizeArchivePath, type ArchiveEntry, type PickedFileLike } from "./archive_extractor.ts";

const HANDLE_DB = "openbof-web-handles";
const HANDLE_STORE = "sources";
const LAST_SOURCE_KEY = "last-disc-source";

type PermissionMode = { mode: "read" };

interface PermissionAware {
  queryPermission?(opts: PermissionMode): Promise<PermissionState>;
  requestPermission?(opts: PermissionMode): Promise<PermissionState>;
}

export interface FileHandleLike extends PermissionAware {
  readonly kind: "file";
  readonly name: string;
  getFile(): Promise<PickedFileLike>;
}

export interface DirectoryHandleLike extends PermissionAware {
  readonly kind: "directory";
  readonly name: string;
  entries(): AsyncIterable<[string, FileHandleLike | DirectoryHandleLike]>;
}

export type SourceHandle = FileHandleLike | DirectoryHandleLike;

export interface SavedSource {
  name: string;
  handles: SourceHandle[];
  savedAt: number;
}

interface PickerWindow {
  showDirectoryPicker?: (options?: { mode?: "read" }) => Promise<DirectoryHandleLike>;
  showOpenFilePicker?: (options?: { multiple?: boolean }) => Promise<FileHandleLike[]>;
}

export function pickerSupport(win: Window): { files: boolean; directory: boolean } {
  const pickers = win as Window & PickerWindow;
  return {
    files: typeof pickers.showOpenFilePicker === "function",
    directory: typeof pickers.showDirectoryPicker === "function",
  };
}

export async function pickSourceHandles(win: Window, kind: "files" | "directory"): Promise<SourceHandle[]> {
  const pickers = win as Window & PickerWindow;
  if (kind === "directory" && pickers.showDirectoryPicker) {
    return [await pickers.showDirectoryPicker({ mode: "read" })];
  }
  if (kind === "files" && pickers.showOpenFilePicker) {
    return pickers.showOpenFilePicker({ multiple: true });
  }
  return [];
}

function withStore<T>(mode: IDBTransactionMode, run: (store: IDBObjectStore) => IDBRequest, empty: T): Promise<T> {
  if (typeof indexedDB === "undefined") return Promise.resolve(empty);
  return new Promise<T>((resolve) => {
    const open = indexedDB.open(HANDLE_DB, 1);
    open.onupgradeneeded = () => {
      if (!open.result.objectStoreNames.contains(HANDLE_STORE)) open.result.createObjectStore(HANDLE_STORE);
    };
    open.onerror = () => resolve(empty);
    open.onsuccess = () => {
      const req = run(open.result.transaction(HANDLE_STORE, mode).objectStore(HANDLE_STORE));
      req.onsuccess = () => resolve((req.result as T | undefined) ?? empty);
      req.onerror = () => resolve(empty);
    };
  });
}

export async function saveSourceHandles(handles: SourceHandle[]): Promise<void> {
  if (!handles.length) return;
  const name = handles.length === 1 ? (handles[0]?.name ?? "Disc") : `${handles.length} disc files`;
  const record: SavedSource = { name, handles, savedAt: Date.now() };
  try {
    await withStore("readwrite", (store) => store.put(record, LAST_SOURCE_KEY), undefined);
  } catch {
    // Some browsers refuse to clone handles (private mode); Resume stays unavailable.
  }
}

export async function loadSavedSource(): Promise<SavedSource | null> {
  const value = await withStore<SavedSource | null>("readonly", (store) => store.get(LAST_SOURCE_KEY), null);
  return value && Array.isArray(value.handles) && value.handles.length ? value : null;
}

export async function forgetSavedSource(): Promise<void> {
  await withStore("readwrite", (store) => store.delete(LAST_SOURCE_KEY), undefined);
}

async function ensureReadPermission(handle: PermissionAware): Promise<boolean> {
  if ((await handle.queryPermission?.({ mode: "read" })) === "granted") return true;
  if (typeof handle.requestPermission !== "function") return true;
  return (await handle.requestPermission({ mode: "read" })) === "granted";
}

async function readFileHandle(handle: FileHandleLike, rel: string): Promise<ArchiveEntry> {
  const file = await handle.getFile();
  return { path: sanitizeArchivePath(rel), data: new Uint8Array(await file.arrayBuffer()) };
}

async function walkHandle(handle: SourceHandle, rel: string, out: ArchiveEntry[]): Promise<void> {
  if (handle.kind === "file") {
    out.push(await readFileHandle(handle, rel));
    return;
  }
  for await (const [name, child] of handle.entries()) {
    await walkHandle(child, rel ? `${rel}/${name}` : name, out);
  }
}

// Reads every file under the handles into memory (directory roots keep their folder prefix).
export async function entriesFromHandles(handles: readonly SourceHandle[]): Promise<ArchiveEntry[]> {
  const out: ArchiveEntry[] = [];
  for (const handle of handles) {
    if (!(await ensureReadPermission(handle))) throw new Error(`Read permission denied for ${handle.name}`);
    await walkHandle(handle, handle.name, out);
  }
  return out;
}
