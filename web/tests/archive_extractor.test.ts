import assert from "node:assert/strict";
import crypto from "node:crypto";
import test from "node:test";
import zlib from "node:zlib";

import {
  SEVEN_ZIP_MAGIC,
  collectEntriesFromFiles,
  extract7zEntries,
  extractAndMountDisc,
  extractZipEntries,
  fetchDiscSourceFromUrl,
  parseCueReferences,
  resolveDiscMount,
  sanitizeArchivePath,
  stageEntriesToVFS,
  type ArchiveVFS,
  type BinaryInput,
  type ExtractedCacheStore,
  type SevenZipAdapter,
} from "../archive_extractor.ts";

interface MemoryFS extends ArchiveVFS {
  files: Map<string, Uint8Array>;
  dirs: Set<string>;
}

function makeMemoryFS(): MemoryFS {
  const files = new Map<string, Uint8Array>();
  const dirs = new Set<string>(["/"]);
  return {
    files,
    dirs,
    analyzePath(p: string) {
      return { exists: dirs.has(p) || files.has(p) };
    },
    mkdir(p: string) {
      dirs.add(p);
    },
    mkdirTree(p: string) {
      let cur = "";
      for (const part of p.split("/").filter(Boolean)) {
        cur += `/${part}`;
        dirs.add(cur);
      }
    },
    writeFile(p: string, bytes: Uint8Array) {
      files.set(p, new Uint8Array(bytes));
    },
    readFile(p: string): BinaryInput {
      const hit = files.get(p);
      if (!hit) throw new Error(`ENOENT: ${p}`);
      return hit;
    },
    readdir(p: string): string[] {
      const prefix = p === "/" ? "/" : `${p}/`;
      const names = new Set<string>();
      for (const k of [...dirs, ...files.keys()]) {
        if (k === p || !k.startsWith(prefix)) continue;
        const head = k.slice(prefix.length).split("/")[0];
        if (head) names.add(head);
      }
      return [".", "..", ...names];
    },
    stat(p: string) {
      return { mode: dirs.has(p) ? 0o040755 : 0o100644, isDir: dirs.has(p) };
    },
    isDir(mode: number) {
      return (mode & 0o170000) === 0o040000;
    },
  };
}

interface ZipBuildItem {
  name: string;
  data: string | Uint8Array | Buffer;
  deflate: boolean;
}

function buildZip(items: ZipBuildItem[]): Uint8Array {
  const localParts: Buffer[] = [];
  const centralParts: Buffer[] = [];
  let offset = 0;
  for (const item of items) {
    const nameBuf = Buffer.from(item.name, "utf8");
    const raw = Buffer.from(item.data);
    const compressed = item.deflate ? zlib.deflateRawSync(raw) : raw;
    const method = item.deflate ? 8 : 0;

    const lfh = Buffer.alloc(30);
    lfh.writeUInt32LE(0x04034b50, 0);
    lfh.writeUInt16LE(20, 4);
    lfh.writeUInt16LE(method, 8);
    lfh.writeUInt32LE(compressed.length, 18);
    lfh.writeUInt32LE(raw.length, 22);
    lfh.writeUInt16LE(nameBuf.length, 26);
    localParts.push(lfh, nameBuf, compressed);

    const cdh = Buffer.alloc(46);
    cdh.writeUInt32LE(0x02014b50, 0);
    cdh.writeUInt16LE(20, 4);
    cdh.writeUInt16LE(20, 6);
    cdh.writeUInt16LE(method, 10);
    cdh.writeUInt32LE(compressed.length, 20);
    cdh.writeUInt32LE(raw.length, 24);
    cdh.writeUInt16LE(nameBuf.length, 28);
    cdh.writeUInt32LE(offset, 42);
    centralParts.push(cdh, nameBuf);
    offset += lfh.length + nameBuf.length + compressed.length;
  }
  const cdSize = centralParts.reduce((sum, b) => sum + b.length, 0);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(items.length, 8);
  eocd.writeUInt16LE(items.length, 10);
  eocd.writeUInt32LE(cdSize, 12);
  eocd.writeUInt32LE(offset, 16);
  return new Uint8Array(Buffer.concat([...localParts, ...centralParts, eocd]));
}

test("rejects path traversal entries", () => {
  for (const bad of ["../escape.bin", "/abs/disc.iso", "a/../../b.cue", "C:\\disc.bin"]) {
    assert.throws(() => sanitizeArchivePath(bad));
  }
});

test("extracts deflate .zip, resolves case-insensitive .cue tracks, and caches by SHA-256", async () => {
  const cueText = 'FILE "GAME.BIN" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n';
  const zipBytes = buildZip([
    { name: "Disc/game.cue", data: cueText, deflate: true },
    { name: "Disc/game.bin", data: Buffer.alloc(64, 0x2a), deflate: true },
  ]);
  const digest = crypto.createHash("sha256").update(zipBytes).digest("hex");
  const cacheMap = new Map<string, Uint8Array>();
  const cacheStore: ExtractedCacheStore = {
    async get(k: string) {
      return cacheMap.get(k) ?? null;
    },
    async put(k: string, v: Uint8Array) {
      cacheMap.set(k, v);
    },
  };

  const first = await extractAndMountDisc({
    bytes: zipBytes,
    name: "game.zip",
    sha256: digest,
    cacheStore,
    fs: makeMemoryFS(),
  });
  assert.equal(first.format, "zip");
  assert.equal(first.cuePath, "/disc/Disc/game.cue");
  assert.equal(first.tracks.length, 1);
  assert.equal(first.tracks[0]?.path, "/disc/Disc/game.bin");
  assert.equal(first.fromExtractedCache, false);

  const second = await extractAndMountDisc({
    bytes: zipBytes,
    name: "game.zip",
    sha256: digest,
    cacheStore,
    fs: makeMemoryFS(),
  });
  assert.equal(second.fromExtractedCache, true);

  await assert.rejects(() =>
    extractAndMountDisc({
      bytes: zipBytes,
      name: "game.zip",
      sha256: "f".repeat(64),
      cacheStore,
      fs: makeMemoryFS(),
    }),
  );
});

test("rejects zip traversal and missing .cue tracks", async () => {
  const evilZip = buildZip([{ name: "../escape.bin", data: Buffer.from("nope"), deflate: false }]);
  await assert.rejects(() => extractZipEntries(evilZip));

  const badCueZip = buildZip([{ name: "bad.cue", data: 'FILE "missing.bin" BINARY\n', deflate: false }]);
  await assert.rejects(
    () => extractAndMountDisc({ bytes: badCueZip, name: "bad.zip", cacheMode: "none", fs: makeMemoryFS() }),
    /CUE track not found/,
  );
});

test("extracts .7z via extract() and Emscripten 7z-wasm adapters with SHA-256 cache hit", async () => {
  const fake7z = new Uint8Array([...SEVEN_ZIP_MAGIC, 0x00, 0x04, 0x00, 0x00]);
  const cacheMap = new Map<string, Uint8Array>();
  const cacheStore: ExtractedCacheStore = {
    async get(k: string) {
      return cacheMap.get(k) ?? null;
    },
    async put(k: string, v: Uint8Array) {
      cacheMap.set(k, v);
    },
  };

  let calls = 0;
  const adapter: SevenZipAdapter = {
    async extract() {
      calls += 1;
      return [{ path: "track.bin", data: new Uint8Array(32).fill(7) }];
    },
  };

  const first = await extractAndMountDisc({
    bytes: fake7z,
    name: "disc.7z",
    adapter,
    cacheStore,
    fs: makeMemoryFS(),
  });
  assert.equal(first.format, "7z");
  assert.equal(first.cuePath, "/disc/auto.cue");
  assert.equal(calls, 1);

  const second = await extractAndMountDisc({
    bytes: fake7z,
    name: "disc.7z",
    adapter,
    cacheStore,
    fs: makeMemoryFS(),
  });
  assert.equal(second.fromExtractedCache, true);
  assert.equal(calls, 1);

  const emFs = makeMemoryFS();
  const wasmEntries = await extract7zEntries(fake7z, {
    adapter: {
      async createModule() {
        return {
          FS: emFs,
          callMain(argv: string[]) {
            assert.equal(argv[0], "x");
            emFs.mkdirTree?.("/out/sub");
            emFs.writeFile("/out/sub/disc.iso", new Uint8Array(16).fill(3));
            return 0;
          },
        };
      },
    },
  });
  assert.equal(wasmEntries.length, 1);
  assert.equal(wasmEntries[0]?.path, "sub/disc.iso");

  await assert.rejects(() => extract7zEntries(new Uint8Array([1, 2, 3, 4, 5, 6]), { adapter }), /signature/);
});

test("passes .bfs images through without synthesizing a .cue", async () => {
  const bfsMount = await extractAndMountDisc({
    bytes: new Uint8Array([0x42, 0x46, 0x53, 0x31]),
    name: "disc.bfs",
    cacheMode: "none",
    fs: makeMemoryFS(),
  });
  assert.equal(bfsMount.kind, "bfs");
  assert.equal(bfsMount.format, "bfs");
  assert.equal(bfsMount.bfsPath, "/disc/disc.bfs");
  assert.equal(bfsMount.cuePath, null);
});

test("resolves .7z with nested .bin/.cue and extracted disc or pack folders", async () => {
  const fake7z = new Uint8Array([...SEVEN_ZIP_MAGIC, 0x00, 0x04, 0x00, 0x00]);
  const cueText = 'FILE "BOF3.BIN" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n';
  const nested7z = await extractAndMountDisc({
    bytes: fake7z,
    name: "bof3.7z",
    cacheMode: "none",
    adapter: {
      async extract() {
        return [
          { path: "USA/bof3.cue", data: new TextEncoder().encode(cueText) },
          { path: "USA/bof3.bin", data: new Uint8Array(64).fill(9) },
        ];
      },
    },
    fs: makeMemoryFS(),
  });
  assert.equal(nested7z.kind, "cue");
  assert.equal(nested7z.cuePath, "/disc/USA/bof3.cue");
  assert.equal(nested7z.folderPath, "/disc/USA");
  assert.equal(nested7z.tracks[0]?.path, "/disc/USA/bof3.bin");

  // Extracted disc folder with single common wrapper dir.
  const wrappedFs = makeMemoryFS();
  const { stagedFiles: wrappedFiles } = stageEntriesToVFS(
    wrappedFs,
    [
      { path: "BOF3_USA/SLUS_004.22", data: new Uint8Array([1, 2]) },
      { path: "BOF3_USA/BIN/ETC/START.EMI", data: new Uint8Array([3, 4, 5]) },
    ],
    "/disc",
  );
  const wrappedMount = resolveDiscMount(wrappedFs, wrappedFiles, { mountRoot: "/disc" });
  assert.equal(wrappedMount.kind, "folder");
  assert.equal(wrappedMount.folderPath, "/disc/BOF3_USA");
  assert.equal(wrappedMount.fileCount, 2);
  assert.equal(wrappedMount.cuePath, null);

  // Extracted flat pack folder.
  const packFs = makeMemoryFS();
  const { stagedFiles: packFiles } = stageEntriesToVFS(
    packFs,
    [
      { path: "pack.toml", data: new TextEncoder().encode("schema = 1\n") },
      { path: "data.luau", data: new TextEncoder().encode("return {}\n") },
    ],
    "/disc",
  );
  const packMount = resolveDiscMount(packFs, packFiles, { mountRoot: "/disc" });
  assert.equal(packMount.kind, "folder");
  assert.equal(packMount.folderPath, "/disc");
  assert.equal(packMount.fileCount, 2);

  // Empty/unrecognized folder still rejects cleanly.
  const badFs = makeMemoryFS();
  const { stagedFiles: badFiles } = stageEntriesToVFS(
    badFs,
    [{ path: "notes/readme.txt", data: new Uint8Array([65]) }],
    "/disc",
  );
  assert.throws(() => resolveDiscMount(badFs, badFiles, { mountRoot: "/disc" }), /extracted disc\/pack folder/);
});

test("fetchDiscSourceFromUrl loads remote .cue with sibling .bin and folder manifest.json", async () => {
  const cueText = 'FILE "game.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n';
  assert.deepEqual(parseCueReferences(cueText), [{ name: "game.bin", type: "BINARY" }]);

  const routes = new Map<string, Uint8Array>([
    ["https://example.invalid/disc/game.cue", new TextEncoder().encode(cueText)],
    ["https://example.invalid/disc/game.bin", new Uint8Array(48).fill(0x55)],
    [
      "https://example.invalid/extracted/manifest.json",
      new TextEncoder().encode(
        JSON.stringify({
          base: "https://example.invalid/extracted/",
          files: ["SLUS_004.22", { path: "BIN/ETC/START.EMI" }],
        }),
      ),
    ],
    ["https://example.invalid/extracted/SLUS_004.22", new Uint8Array([1, 2, 3])],
    ["https://example.invalid/extracted/BIN/ETC/START.EMI", new Uint8Array([4, 5, 6, 7])],
  ]);
  const fetchMock = async (u: string): Promise<Response> => {
    const body = routes.get(u);
    if (!body) return new Response("missing", { status: 404 });
    const copy = new Uint8Array(body.byteLength);
    copy.set(body);
    return new Response(copy.buffer, { status: 200 });
  };

  const cueMount = await fetchDiscSourceFromUrl({
    url: "https://example.invalid/disc/game.cue",
    cacheMode: "none",
    fetchImpl: fetchMock,
    fs: makeMemoryFS(),
  });
  assert.equal(cueMount.kind, "cue");
  assert.equal(cueMount.format, "cue");
  assert.equal(cueMount.cuePath, "/disc/game.cue");
  assert.equal(cueMount.tracks[0]?.path, "/disc/game.bin");

  const folderMount = await fetchDiscSourceFromUrl({
    url: "https://example.invalid/extracted/manifest.json",
    format: "manifest",
    cacheMode: "none",
    fetchImpl: fetchMock,
    fs: makeMemoryFS(),
  });
  assert.equal(folderMount.kind, "folder");
  assert.equal(folderMount.format, "manifest");
  assert.equal(folderMount.folderPath, "/disc");
  assert.equal(folderMount.fileCount, 2);

  const picked = await collectEntriesFromFiles([
    {
      name: "START.EMI",
      webkitRelativePath: "MyDisc/BIN/ETC/START.EMI",
      async arrayBuffer() {
        return new Uint8Array([9, 8]).buffer;
      },
    },
  ]);
  assert.deepEqual(picked.map((e) => e.path), ["MyDisc/BIN/ETC/START.EMI"]);
});
