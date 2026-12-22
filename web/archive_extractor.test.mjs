import assert from "node:assert/strict";
import crypto from "node:crypto";
import test from "node:test";
import zlib from "node:zlib";

import {
  SEVEN_ZIP_MAGIC,
  extract7zEntries,
  extractAndMountDisc,
  extractZipEntries,
  sanitizeArchivePath,
} from "./archive_extractor.mjs";

function makeMemoryFS() {
  const files = new Map();
  const dirs = new Set(["/"]);
  return {
    files,
    dirs,
    analyzePath(p) {
      return { exists: dirs.has(p) || files.has(p) };
    },
    mkdir(p) {
      dirs.add(p);
    },
    mkdirTree(p) {
      let cur = "";
      for (const part of p.split("/").filter(Boolean)) {
        cur += `/${part}`;
        dirs.add(cur);
      }
    },
    writeFile(p, bytes) {
      files.set(p, new Uint8Array(bytes));
    },
    readFile(p) {
      if (!files.has(p)) throw new Error(`ENOENT: ${p}`);
      return files.get(p);
    },
    readdir(p) {
      const prefix = p === "/" ? "/" : `${p}/`;
      const names = new Set();
      for (const k of [...dirs, ...files.keys()]) {
        if (k === p || !k.startsWith(prefix)) continue;
        names.add(k.slice(prefix.length).split("/")[0]);
      }
      return [".", "..", ...names];
    },
    stat(p) {
      return { mode: dirs.has(p) ? 0o040755 : 0o100644, isDir: dirs.has(p) };
    },
    isDir(mode) {
      return (mode & 0o170000) === 0o040000;
    },
  };
}

function buildZip(items) {
  const localParts = [];
  const centralParts = [];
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
  const cacheMap = new Map();
  const cacheStore = {
    async get(k) {
      return cacheMap.get(k) ?? null;
    },
    async put(k, v) {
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
  assert.equal(first.tracks[0].path, "/disc/Disc/game.bin");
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
  const cacheMap = new Map();
  const cacheStore = {
    async get(k) {
      return cacheMap.get(k) ?? null;
    },
    async put(k, v) {
      cacheMap.set(k, v);
    },
  };

  let calls = 0;
  const adapter = {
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
          callMain(argv) {
            assert.equal(argv[0], "x");
            emFs.mkdirTree("/out/sub");
            emFs.writeFile("/out/sub/disc.iso", new Uint8Array(16).fill(3));
            return 0;
          },
        };
      },
    },
  });
  assert.equal(wasmEntries.length, 1);
  assert.equal(wasmEntries[0].path, "sub/disc.iso");

  await assert.rejects(() => extract7zEntries(new Uint8Array([1, 2, 3, 4, 5, 6]), { adapter }), /signature/);
});

test("passes .bfs images through without synthesizing a .cue", async () => {
  const bfsMount = await extractAndMountDisc({
    bytes: new Uint8Array([0x42, 0x46, 0x53, 0x31]),
    name: "disc.bfs",
    cacheMode: "none",
    fs: makeMemoryFS(),
  });
  assert.equal(bfsMount.format, "bfs");
  assert.equal(bfsMount.bfsPath, "/disc/disc.bfs");
  assert.equal(bfsMount.cuePath, null);
});
