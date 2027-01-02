// Shared IndexedDB persistence for File System Access handles (bof3-web-handles v1).
import { sanitizeArchivePath, type ArchiveEntry, type PickedFileLike } from "./archive_extractor.ts";

const HANDLE_DB = "bof3-web-handles";
const HANDLE_STORE = "folders";
const LAST_FOLDER_KEY = "last-disc-folder";
const LAST_FILES_KEY = "last-disc-files";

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

// Exact record shape shared with bof3-enhanced and bof3-previews for "last-disc-folder".
export interface SavedFolderRecord {
  name: string;
  handle: DirectoryHandleLike;
  savedAt: number;
}

export interface SavedFilesRecord {
  name: string;
  handles: FileHandleLike[];
  savedAt: number;
}

export interface SavedSource {
  kind: "folder" | "files";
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

function withStore<T>(
  mode: IDBTransactionMode,
  run: (store: IDBObjectStore, tx: IDBTransaction) => Promise<T>,
  empty: T,
): Promise<T> {
  if (typeof indexedDB === "undefined") return Promise.resolve(empty);
  return new Promise<T>((resolve) => {
    const open = indexedDB.open(HANDLE_DB, 1);
    open.onupgradeneeded = () => {
      if (!open.result.objectStoreNames.contains(HANDLE_STORE)) {
        open.result.createObjectStore(HANDLE_STORE);
      }
    };
    open.onerror = () => resolve(empty);
    open.onsuccess = () => {
      const tx = open.result.transaction(HANDLE_STORE, mode);
      run(tx.objectStore(HANDLE_STORE), tx)
        .then(resolve)
        .catch(() => resolve(empty));
    };
  });
}

function readStoreKey<T>(store: IDBObjectStore, key: string): Promise<T | null> {
  return new Promise((resolve) => {
    const req = store.get(key);
    req.onsuccess = () => resolve((req.result as T | undefined) ?? null);
    req.onerror = () => resolve(null);
  });
}

function waitTx(tx: IDBTransaction): Promise<void> {
  return new Promise((resolve) => {
    tx.oncomplete = () => resolve();
    tx.onerror = () => resolve();
  });
}

export async function saveSourceHandles(handles: SourceHandle[]): Promise<void> {
  if (!handles.length) return;
  const now = Date.now();
  const single = handles[0];
  try {
    await withStore(
      "readwrite",
      (store, tx) => {
        if (handles.length === 1 && single && single.kind === "directory") {
          const record: SavedFolderRecord = { name: single.name || "Disc folder", handle: single, savedAt: now };
          store.put(record, LAST_FOLDER_KEY);
          store.delete(LAST_FILES_KEY);
        } else {
          const fileHandles = handles.filter((h): h is FileHandleLike => h.kind === "file");
          if (!fileHandles.length) return Promise.resolve();
          const name = fileHandles.length === 1 ? (fileHandles[0]?.name ?? "Disc") : `${fileHandles.length} disc files`;
          const record: SavedFilesRecord = { name, handles: fileHandles, savedAt: now };
          store.put(record, LAST_FILES_KEY);
          store.delete(LAST_FOLDER_KEY);
        }
        return waitTx(tx);
      },
      undefined,
    );
  } catch {
    // Some browsers refuse to clone handles (private mode); Resume stays unavailable.
  }
}

function pickNewestSource(
  folderRec: SavedFolderRecord | null,
  filesRec: SavedFilesRecord | null,
): SavedSource | null {
  const folder: SavedSource | null = folderRec?.handle
    ? {
        kind: "folder",
        name: folderRec.name || folderRec.handle.name || "Disc folder",
        handles: [folderRec.handle],
        savedAt: typeof folderRec.savedAt === "number" ? folderRec.savedAt : 0,
      }
    : null;
  const files: SavedSource | null =
    filesRec && Array.isArray(filesRec.handles) && filesRec.handles.length
      ? {
          kind: "files",
          name: filesRec.name || "Disc files",
          handles: filesRec.handles,
          savedAt: typeof filesRec.savedAt === "number" ? filesRec.savedAt : 0,
        }
      : null;
  if (folder && files) return folder.savedAt >= files.savedAt ? folder : files;
  return folder ?? files;
}

export async function loadSavedSource(): Promise<SavedSource | null> {
  return withStore<SavedSource | null>(
    "readonly",
    async (store) => {
      const [folderRec, filesRec] = await Promise.all([
        readStoreKey<SavedFolderRecord>(store, LAST_FOLDER_KEY),
        readStoreKey<SavedFilesRecord>(store, LAST_FILES_KEY),
      ]);
      return pickNewestSource(folderRec, filesRec);
    },
    null,
  );
}

export async function forgetSavedSource(): Promise<void> {
  await withStore(
    "readwrite",
    (store, tx) => {
      store.delete(LAST_FOLDER_KEY);
      store.delete(LAST_FILES_KEY);
      return waitTx(tx);
    },
    undefined,
  );
}

export async function hasGrantedReadPermission(handles: readonly SourceHandle[]): Promise<boolean> {
  if (!handles.length) return false;
  for (const handle of handles) {
    if (typeof handle.queryPermission !== "function") return false;
    if ((await handle.queryPermission({ mode: "read" })) !== "granted") return false;
  }
  return true;
}

async function ensureReadPermission(handle: PermissionAware): Promise<boolean> {
  if ((await handle.queryPermission?.({ mode: "read" })) === "granted") return true;
  if (typeof handle.requestPermission !== "function") return true;
  return (await handle.requestPermission({ mode: "read" })) === "granted";
}

// Keep large data tracks file-backed. Archive entries intentionally materialize their bytes.
export async function readTrackFile(handle: FileHandleLike): Promise<File> {
  if (!(await ensureReadPermission(handle))) throw new Error("Data track read permission required.");
  const file = await handle.getFile();
  if (!(file instanceof File)) throw new Error("A local data track is required.");
  return file;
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
