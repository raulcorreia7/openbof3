import assert from "node:assert/strict";
import test from "node:test";
import {
  forgetOpfsDiscCache,
  formatByteSize,
  formatCacheQuotaBadge,
  loadDiscCachePreferences,
  loadOpfsDiscEntries,
  OPFS_CACHE_ROOT,
  OPFS_CACHE_VERSION_DIR,
  OPFS_FILES_DIR,
  OPFS_MANIFEST_FILE,
  PREF_AUTO_LAUNCH_KEY,
  PREF_REMEMBER_DISC_KEY,
  probeOpfsDiscCache,
  queryStorageQuota,
  saveDiscCachePreferences,
  saveDiscToOpfsCache,
  validateCachedDiscManifest,
  type KeyValueStorageLike,
  type OpfsDirectoryHandleLike,
  type OpfsFileHandleLike,
  type OpfsWritableLike,
  type StorageManagerLike,
} from "../disc_cache.ts";
import {
  forgetSavedSource,
  hasGrantedReadPermission,
  loadSavedSource,
  saveSourceHandles,
  type DirectoryHandleLike,
  type FileHandleLike,
  type SavedFolderRecord,
} from "../handle_store.ts";
import { bindWasmModule, createRuntimeReadyGate, waitForRuntimeReady } from "../wasm_host.ts";

class MemoryOpfsFile implements OpfsFileHandleLike {
  readonly kind = "file" as const;
  readonly name: string;
  bytes: Uint8Array;

  constructor(name: string, initial = new Uint8Array()) {
    this.name = name;
    this.bytes = initial;
  }

  async getFile() {
    const copy = new Uint8Array(this.bytes);
    return {
      name: this.name,
      size: copy.byteLength,
      async arrayBuffer() {
        return copy.buffer;
      },
    };
  }

  async createWritable(): Promise<OpfsWritableLike> {
    const chunks: Uint8Array[] = [];
    return {
      write: async (data) => {
        chunks.push(typeof data === "string" ? new TextEncoder().encode(data) : new Uint8Array(data));
      },
      close: async () => {
        const merged = new Uint8Array(chunks.reduce((sum, c) => sum + c.byteLength, 0));
        let offset = 0;
        for (const chunk of chunks) {
          merged.set(chunk, offset);
          offset += chunk.byteLength;
        }
        this.bytes = merged;
      },
    };
  }
}

class MemoryOpfsDir implements OpfsDirectoryHandleLike {
  readonly kind = "directory" as const;
  readonly name: string;
  readonly dirs = new Map<string, MemoryOpfsDir>();
  readonly files = new Map<string, MemoryOpfsFile>();

  constructor(name: string) {
    this.name = name;
  }

  private getOrCreate<T>(map: Map<string, T>, name: string, create: boolean, build: () => T): T {
    const existing = map.get(name);
    if (existing) return existing;
    if (create) {
      const created = build();
      map.set(name, created);
      return created;
    }
    throw new Error(`Entry not found: ${name}`);
  }

  async getDirectoryHandle(name: string, options?: { create?: boolean }): Promise<MemoryOpfsDir> {
    return this.getOrCreate(this.dirs, name, Boolean(options?.create), () => new MemoryOpfsDir(name));
  }

  async getFileHandle(name: string, options?: { create?: boolean }): Promise<MemoryOpfsFile> {
    return this.getOrCreate(this.files, name, Boolean(options?.create), () => new MemoryOpfsFile(name));
  }

  async removeEntry(name: string): Promise<void> {
    if (!this.dirs.delete(name) && !this.files.delete(name)) {
      throw new Error(`Entry not found: ${name}`);
    }
  }
}

interface MockIdbState {
  dbName: string;
  version: number;
  stores: Map<string, Map<string, unknown>>;
}

function makeIdbReq<T>(result: T): IDBRequest<T> {
  const req = { result, onsuccess: null, onerror: null } as unknown as IDBRequest<T>;
  queueMicrotask(() => req.onsuccess?.(new Event("success")));
  return req;
}

function createMockIdbFactory(): { factory: IDBFactory; state: MockIdbState } {
  const state: MockIdbState = { dbName: "", version: 0, stores: new Map() };
  const db = {
    objectStoreNames: { contains: (name: string) => state.stores.has(name) },
    createObjectStore: (name: string) => {
      if (!state.stores.has(name)) state.stores.set(name, new Map());
      return {};
    },
    transaction: (storeName: string) => {
      const map = state.stores.get(storeName);
      if (!map) throw new Error(`Missing object store: ${storeName}`);
      const tx = {
        oncomplete: null as (() => void) | null,
        onerror: null as (() => void) | null,
        objectStore: () => ({
          put: (value: unknown, key: string) => {
            map.set(key, value);
            return makeIdbReq(key);
          },
          get: (key: string) => makeIdbReq(map.get(key)),
          delete: (key: string) => {
            map.delete(key);
            return makeIdbReq(undefined);
          },
        }),
      };
      queueMicrotask(() => tx.oncomplete?.());
      return tx;
    },
  };
  const factory = {
    open: (name: string, version = 1) => {
      if (state.version > 0 && version < state.version) throw new Error("VersionError");
      const needsUpgrade = state.version === 0 || version > state.version;
      state.dbName = name;
      state.version = version;
      const req = { result: db, onupgradeneeded: null, onsuccess: null, onerror: null } as unknown as IDBOpenDBRequest;
      queueMicrotask(() => {
        if (needsUpgrade) req.onupgradeneeded?.(new Event("upgradeneeded") as IDBVersionChangeEvent);
        req.onsuccess?.(new Event("success"));
      });
      return req;
    },
  } as unknown as IDBFactory;
  return { factory, state };
}

async function withMockIndexedDb<T>(factory: IDBFactory, run: () => Promise<T>): Promise<T> {
  const host = globalThis as { indexedDB?: IDBFactory };
  const prev = host.indexedDB;
  host.indexedDB = factory;
  try {
    return await run();
  } finally {
    if (prev === undefined) delete host.indexedDB;
    else host.indexedDB = prev;
  }
}

test("OPFS bof3-disc-cache/v1 round-trip, manifest schema, overwrite cleanup, and forget", async () => {
  const root = new MemoryOpfsDir("opfs-root");
  let persistCalls = 0;
  const storage: StorageManagerLike = {
    getDirectory: async () => root,
    persist: async () => {
      persistCalls += 1;
      return true;
    },
    persisted: async () => persistCalls > 0,
    estimate: async () => ({ usage: 512 * 1024, quota: 2 * 1024 * 1024 * 1024 }),
  };

  assert.equal(await probeOpfsDiscCache(storage), null);

  const cueBytes = new TextEncoder().encode('FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n');
  const binBytes = new Uint8Array([0x42, 0x4f, 0x46, 0x33, 0x01, 0x02]);
  const manifest = await saveDiscToOpfsCache({
    name: "Breath of Fire III",
    kind: "image",
    entryPath: "/disc/disc.cue",
    entries: [
      { path: "disc.cue", data: cueBytes },
      { path: "sub/disc.bin", data: binBytes },
    ],
    storage,
  });

  assert.ok(manifest);
  assert.equal(persistCalls, 1);
  assert.equal(manifest.version, 1);
  assert.equal(manifest.name, "Breath of Fire III");
  assert.equal(manifest.kind, "image");
  assert.equal(manifest.entryPath, "/disc/disc.cue");
  assert.equal(manifest.totalBytes, cueBytes.byteLength + binBytes.byteLength);
  assert.equal(manifest.files.length, 2);

  // Verify exact OPFS directory layout: bof3-disc-cache/v1/manifest.json and files/<path>.
  const cacheDir = await root.getDirectoryHandle(OPFS_CACHE_ROOT);
  const v1Dir = await cacheDir.getDirectoryHandle(OPFS_CACHE_VERSION_DIR);
  const manifestFile = await v1Dir.getFileHandle(OPFS_MANIFEST_FILE);
  const parsed = JSON.parse(new TextDecoder().decode(manifestFile.bytes)) as Record<string, unknown>;
  assert.equal(parsed.version, 1);
  assert.equal(parsed.kind, "image");
  const filesDir = await v1Dir.getDirectoryHandle(OPFS_FILES_DIR);
  assert.ok(await filesDir.getFileHandle("disc.cue"));
  assert.ok(await (await filesDir.getDirectoryHandle("sub")).getFileHandle("disc.bin"));

  // Probe and read back without permission prompts.
  const probed = await probeOpfsDiscCache(storage);
  assert.deepEqual(probed, manifest);
  const loaded = await loadOpfsDiscEntries(manifest, storage);
  assert.ok(loaded);
  assert.equal(loaded.length, 2);
  assert.equal(loaded[0]?.path, "disc.cue");
  assert.deepEqual(loaded[0]?.data, cueBytes);
  assert.equal(loaded[1]?.path, "sub/disc.bin");
  assert.deepEqual(loaded[1]?.data, binBytes);

  // Quota badge formatting.
  const quota = await queryStorageQuota(storage);
  assert.equal(quota.persisted, true);
  assert.equal(formatByteSize(1536), "1.5 KB");
  assert.match(formatCacheQuotaBadge(manifest, quota), /^Cache: \d+ B \/ 2\.0 GB$/);

  // Overwriting replaces previous files so stale entries do not remain.
  const folderManifest = await saveDiscToOpfsCache({
    name: "Extracted Folder",
    kind: "folder",
    entryPath: "/disc/BOF3",
    entries: [{ path: "BOF3/SLUS_004.22", data: new Uint8Array([1, 2, 3]) }],
    storage,
  });
  assert.ok(folderManifest);
  assert.equal(folderManifest.kind, "folder");
  const reloaded = await loadOpfsDiscEntries(folderManifest, storage);
  assert.equal(reloaded?.length, 1);

  // Forget clears bof3-disc-cache/v1/.
  assert.equal(await forgetOpfsDiscCache(storage), true);
  assert.equal(await probeOpfsDiscCache(storage), null);
  assert.equal(formatCacheQuotaBadge(null, quota), "Cache: empty (2.0 GB free)");
});

test("OPFS cache rejects path traversal and malformed manifests", async () => {
  const root = new MemoryOpfsDir("opfs-root");
  const storage: StorageManagerLike = { getDirectory: async () => root };

  await assert.rejects(
    saveDiscToOpfsCache({
      name: "Bad",
      kind: "image",
      entryPath: "/disc/bad.cue",
      entries: [{ path: "../escape.bin", data: new Uint8Array([1]) }],
      storage,
    }),
  );

  assert.equal(validateCachedDiscManifest(null), null);
  assert.equal(validateCachedDiscManifest({ version: 2 }), null);
  assert.equal(
    validateCachedDiscManifest({
      version: 1,
      name: "Valid",
      kind: "archive",
      entryPath: "/disc",
      totalBytes: 10,
      savedAt: 1,
      files: [{ path: "a.bin", size: 10 }],
    }),
    null,
  );
  assert.equal(
    validateCachedDiscManifest({
      version: 1,
      name: "Valid",
      kind: "image",
      entryPath: "/disc",
      totalBytes: 10,
      savedAt: 1,
      files: [{ path: "../evil.bin", size: 10 }],
    }),
    null,
  );
});

test("bof3-web-handles v1 folders store supports last-disc-folder and last-disc-files compatibility", async () => {
  const { factory, state } = createMockIdbFactory();
  await withMockIndexedDb(factory, async () => {
    const folderHandle: DirectoryHandleLike = {
      kind: "directory",
      name: "BOF3_USA",
      queryPermission: async () => "granted",
      entries: async function* () {},
    };
    await saveSourceHandles([folderHandle]);

    assert.equal(state.dbName, "bof3-web-handles");
    assert.equal(state.version, 1);
    const foldersStore = state.stores.get("folders");
    assert.ok(foldersStore);
    const rawFolder = foldersStore.get("last-disc-folder") as SavedFolderRecord;
    assert.equal(rawFolder.name, "BOF3_USA");
    assert.equal(rawFolder.handle, folderHandle);
    assert.equal(typeof rawFolder.savedAt, "number");
    assert.equal(foldersStore.has("last-disc-files"), false);

    const loadedFolder = await loadSavedSource();
    assert.ok(loadedFolder);
    assert.equal(loadedFolder.kind, "folder");
    assert.equal(loadedFolder.name, "BOF3_USA");
    assert.equal(await hasGrantedReadPermission(loadedFolder.handles), true);

    let requestCalled = false;
    const fileHandle: FileHandleLike = {
      kind: "file",
      name: "bof3.cue",
      queryPermission: async () => "prompt",
      requestPermission: async () => {
        requestCalled = true;
        return "granted";
      },
      getFile: async () => ({ name: "bof3.cue", arrayBuffer: async () => new ArrayBuffer(0) }),
    };
    await saveSourceHandles([fileHandle]);
    assert.equal(foldersStore.has("last-disc-folder"), false);
    assert.equal(foldersStore.has("last-disc-files"), true);

    const loadedFiles = await loadSavedSource();
    assert.ok(loadedFiles);
    assert.equal(loadedFiles.kind, "files");
    assert.equal(loadedFiles.name, "bof3.cue");
    assert.equal(await hasGrantedReadPermission(loadedFiles.handles), false);
    assert.equal(requestCalled, false);

    // Cross-engine coexistence: if enhanced writes a newer last-disc-folder, loadSavedSource picks it.
    foldersStore.set("last-disc-folder", {
      name: "EnhancedDisc",
      handle: folderHandle,
      savedAt: loadedFiles.savedAt + 5000,
    });
    const newest = await loadSavedSource();
    assert.equal(newest?.kind, "folder");
    assert.equal(newest?.name, "EnhancedDisc");

    await forgetSavedSource();
    assert.equal(await loadSavedSource(), null);
    assert.equal(foldersStore.has("last-disc-folder"), false);
    assert.equal(foldersStore.has("last-disc-files"), false);
  });
});

test("disc cache preferences default to true and persist toggles cleanly", () => {
  const map = new Map<string, string>();
  const kv: KeyValueStorageLike = {
    getItem: (k) => map.get(k) ?? null,
    setItem: (k, v) => {
      map.set(k, v);
    },
  };

  assert.deepEqual(loadDiscCachePreferences(null), { rememberDisc: true, autoLaunchCached: true });
  assert.deepEqual(loadDiscCachePreferences(kv), { rememberDisc: true, autoLaunchCached: true });

  saveDiscCachePreferences({ rememberDisc: true, autoLaunchCached: false }, kv);
  assert.equal(map.get(PREF_REMEMBER_DISC_KEY), "true");
  assert.equal(map.get(PREF_AUTO_LAUNCH_KEY), "false");
  assert.deepEqual(loadDiscCachePreferences(kv), { rememberDisc: true, autoLaunchCached: false });

  saveDiscCachePreferences({ rememberDisc: false, autoLaunchCached: false }, kv);
  assert.deepEqual(loadDiscCachePreferences(kv), { rememberDisc: false, autoLaunchCached: false });
});

test("OPFS cross-reader restores exact file bytes for v1/files/<path> and flat v1/<path> and rejects truncated files", async () => {
  const cueBytes = new TextEncoder().encode('FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n');
  const binBytes = new Uint8Array([0x42, 0x4f, 0x46, 0x33, 0x10, 0x20, 0x30, 0x40]);

  // 1. Canonical v1/files/<path> layout.
  const canonicalRoot = new MemoryOpfsDir("opfs-canonical");
  const canonicalStorage: StorageManagerLike = { getDirectory: async () => canonicalRoot };
  const canonicalManifest = await saveDiscToOpfsCache({
    name: "Canonical Disc",
    kind: "image",
    entryPath: "/disc/disc.cue",
    entries: [
      { path: "disc.cue", data: cueBytes },
      { path: "tracks/disc.bin", data: binBytes },
    ],
    storage: canonicalStorage,
  });
  assert.ok(canonicalManifest);
  const canonicalEntries = await loadOpfsDiscEntries(canonicalManifest, canonicalStorage);
  assert.ok(canonicalEntries);
  assert.equal(canonicalEntries.length, 2);
  assert.deepEqual(canonicalEntries[0]?.data, cueBytes);
  assert.deepEqual(canonicalEntries[1]?.data, binBytes);

  // 2. Legacy flat v1/<path> layout fallback.
  const flatRoot = new MemoryOpfsDir("opfs-flat");
  const flatStorage: StorageManagerLike = { getDirectory: async () => flatRoot };
  const flatV1 = await (await flatRoot.getDirectoryHandle(OPFS_CACHE_ROOT, { create: true })).getDirectoryHandle(
    OPFS_CACHE_VERSION_DIR,
    { create: true },
  );
  const flatCue = await flatV1.getFileHandle("disc.cue", { create: true });
  const flatCueW = await flatCue.createWritable();
  await flatCueW.write(cueBytes);
  await flatCueW.close();
  const flatSub = await flatV1.getDirectoryHandle("tracks", { create: true });
  const flatBin = await flatSub.getFileHandle("disc.bin", { create: true });
  const flatBinW = await flatBin.createWritable();
  await flatBinW.write(binBytes);
  await flatBinW.close();
  const flatManifestFile = await flatV1.getFileHandle(OPFS_MANIFEST_FILE, { create: true });
  const flatManifestW = await flatManifestFile.createWritable();
  await flatManifestW.write(JSON.stringify(canonicalManifest));
  await flatManifestW.close();

  const flatProbed = await probeOpfsDiscCache(flatStorage);
  assert.deepEqual(flatProbed, canonicalManifest);
  const flatEntries = await loadOpfsDiscEntries(canonicalManifest, flatStorage);
  assert.ok(flatEntries);
  assert.equal(flatEntries.length, 2);
  assert.deepEqual(flatEntries[0]?.data, cueBytes);
  assert.deepEqual(flatEntries[1]?.data, binBytes);

  // 3. Truncated file rejection (file.size !== item.size returns null).
  flatBin.bytes = binBytes.subarray(0, binBytes.byteLength - 2);
  assert.equal(await loadOpfsDiscEntries(canonicalManifest, flatStorage), null);

  const canonicalFilesDir = await (
    await (await canonicalRoot.getDirectoryHandle(OPFS_CACHE_ROOT)).getDirectoryHandle(OPFS_CACHE_VERSION_DIR)
  ).getDirectoryHandle(OPFS_FILES_DIR);
  const canonicalBin = await (await canonicalFilesDir.getDirectoryHandle("tracks")).getFileHandle("disc.bin");
  canonicalBin.bytes = binBytes.subarray(0, 3);
  assert.equal(await loadOpfsDiscEntries(canonicalManifest, canonicalStorage), null);
});

test("runtime readiness gate blocks all OPFS, IDB, and MEMFS writes until runtimeInit and IDBFS syncfs(true) settle", async () => {
  let resolveRuntime!: () => void;
  const runtimeInit = new Promise<void>((resolve) => {
    resolveRuntime = resolve;
  });

  let syncfsCalled = false;
  let syncfsPopulate: boolean | null = null;
  let finishSyncfs!: (err: unknown) => void;
  const memfsWrites: string[] = [];
  const opfsWrites: string[] = [];
  const idbWrites: string[] = [];

  const mockFs = {
    syncfs(populate: boolean, callback: (err: unknown) => void): void {
      syncfsCalled = true;
      syncfsPopulate = populate;
      finishSyncfs = callback;
    },
    writeFile(path: string): void {
      memfsWrites.push(path);
    },
  };

  const gate = createRuntimeReadyGate({
    runtimeInit,
    fs: mockFs,
    idbfsMounted: true,
  });

  const opfsTask = gate.runWhenReady(async () => {
    opfsWrites.push("bof3-disc-cache/v1/manifest.json");
    mockFs.writeFile("/disc/disc.cue");
  });
  const idbTask = gate.runWhenReady(async () => {
    idbWrites.push("bof3-web-handles:last-disc-files");
  });

  await Promise.resolve();
  assert.equal(gate.isReady(), false);
  assert.equal(gate.isIdbfsReady(), false);
  assert.equal(syncfsCalled, false);
  assert.equal(opfsWrites.length, 0);
  assert.equal(idbWrites.length, 0);
  assert.equal(memfsWrites.length, 0);

  // Runtime initializes, triggering async FS.syncfs(true), but IDBFS hydration has not settled yet.
  resolveRuntime();
  await Promise.resolve();
  await Promise.resolve();
  assert.equal(syncfsCalled, true);
  assert.equal(syncfsPopulate, true);
  assert.equal(gate.isReady(), false);
  assert.equal(gate.isIdbfsReady(), false);
  assert.equal(opfsWrites.length, 0);
  assert.equal(idbWrites.length, 0);
  assert.equal(memfsWrites.length, 0);

  // Once IDBFS syncfs(true) settles, all gated OPFS/IDB/MEMFS operations proceed.
  finishSyncfs(null);
  await Promise.all([opfsTask, idbTask]);
  assert.equal(gate.isReady(), true);
  assert.equal(gate.isIdbfsReady(), true);
  assert.deepEqual(opfsWrites, ["bof3-disc-cache/v1/manifest.json"]);
  assert.deepEqual(idbWrites, ["bof3-web-handles:last-disc-files"]);
  assert.deepEqual(memfsWrites, ["/disc/disc.cue"]);
});

test("quick saves distinguish pending persistence, a session copy and a rejected slot", async () => {
  const write = Promise.withResolvers<boolean>();
  const raw = {
    _host_web_quick_save: (slot: number) => Number(slot === 0),
    __idbfsSaved: write.promise,
  } as Parameters<typeof bindWasmModule>[0];
  const host = bindWasmModule(raw);
  const completed: string[] = [];
  const save = host.quickSave(0).then((result) => completed.push(result));
  assert.equal(await host.quickSave(4), "unavailable");
  assert.deepEqual(completed, []);
  write.resolve(true);
  await save;
  assert.deepEqual(completed, ["saved"]);
  raw.__idbfsSaved = Promise.resolve(false);
  assert.equal(await host.quickSave(0), "session");
  delete raw.__idbfsSaved;
  assert.equal(await host.quickSave(0), "session");
});

test("waitForRuntimeReady awaits provided idbfsReady without triggering a duplicate fs.syncfs(true) call", async () => {
  let resolveIdbfs!: () => void;
  const idbfsReady = new Promise<void>((resolve) => {
    resolveIdbfs = resolve;
  });

  let syncfsCalls = 0;
  const mockFs = {
    syncfs(_populate: boolean, callback: (err: unknown) => void): void {
      syncfsCalls += 1;
      callback(null);
    },
  };

  let settled = false;
  const pending = waitForRuntimeReady({
    runtimeInit: Promise.resolve(),
    fs: mockFs,
    idbfsMounted: true,
    idbfsReady,
  }).then((res) => {
    settled = true;
    return res;
  });

  await Promise.resolve();
  await Promise.resolve();
  assert.equal(settled, false);
  assert.equal(syncfsCalls, 0);

  resolveIdbfs();
  const state = await pending;
  assert.equal(settled, true);
  assert.equal(state.idbfsReady, true);
  assert.equal(syncfsCalls, 0);

  // Fallback path when idbfsReady is absent still invokes fs.syncfs(true) once.
  const fallback = await waitForRuntimeReady({
    runtimeInit: Promise.resolve(),
    fs: mockFs,
    idbfsMounted: true,
    idbfsReady: null,
  });
  assert.equal(fallback.idbfsReady, true);
  assert.equal(syncfsCalls, 1);

  const failed = await waitForRuntimeReady({
    runtimeInit: Promise.resolve(),
    idbfsMounted: true,
    idbfsReady: Promise.resolve(false),
  });
  assert.equal(failed.idbfsReady, false);
});
