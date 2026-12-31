import assert from "node:assert/strict";
import { readdirSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

import {
  createWebAudioWorkletController,
  type AudioContextLike,
  type AudioWorkletNodeLike,
} from "../audio_worklet.ts";
import {
  ClickFreeWorkletCore,
  MAX_DRC_SKEW,
  MIN_COSINE_RAMP_MS,
  MIN_JITTER_PREBUFFER_MS,
  MIN_RING_CAPACITY_MS,
  type WorkletControlMessage,
} from "../audio_worklet_processor.ts";

const WEB_DIR = dirname(dirname(fileURLToPath(import.meta.url)));

function makeConstStereo(frames: number, left: number, right: number): Float32Array {
  const out = new Float32Array(frames * 2);
  for (let i = 0; i < frames; i += 1) {
    out[i * 2] = left;
    out[i * 2 + 1] = right;
  }
  return out;
}

function renderFrames(core: ClickFreeWorkletCore, totalFrames: number, blockSize = 128): {
  left: Float32Array;
  right: Float32Array;
} {
  const left = new Float32Array(totalFrames);
  const right = new Float32Array(totalFrames);
  let offset = 0;
  while (offset < totalFrames) {
    const n = Math.min(blockSize, totalFrames - offset);
    const blkL = new Float32Array(n);
    const blkR = new Float32Array(n);
    core.processBlock(blkL, blkR);
    left.set(blkL, offset);
    right.set(blkR, offset);
    offset += n;
  }
  return { left, right };
}

function maxAdjacentDelta(samples: Float32Array): number {
  let maxDelta = 0;
  for (let i = 1; i < samples.length; i += 1) {
    const d = Math.abs((samples[i] ?? 0) - (samples[i - 1] ?? 0));
    if (d > maxDelta) maxDelta = d;
  }
  return maxDelta;
}

test("enforces >=120ms jitter prebuffer watermark and >=500ms ring capacity", () => {
  const sr = 48000;
  const core = new ClickFreeWorkletCore({ sampleRate: sr });

  assert.ok(core.prebufferFrames >= Math.ceil((sr * MIN_JITTER_PREBUFFER_MS) / 1000));
  assert.ok(core.capacityFrames >= Math.ceil((sr * MIN_RING_CAPACITY_MS) / 1000));
  assert.ok(core.rampFrames >= Math.ceil((sr * MIN_COSINE_RAMP_MS) / 1000));

  // Push just below the 120ms watermark: must remain unprimed and output silence.
  core.pushInterleaved(makeConstStereo(core.prebufferFrames - 1, 0.8, -0.6));
  assert.equal(core.isPrimed(), false);
  const pre = renderFrames(core, 256);
  for (let i = 0; i < pre.left.length; i += 1) {
    assert.equal(pre.left[i], 0);
    assert.equal(pre.right[i], 0);
  }

  // Push the final frame to hit the 120ms watermark: must prime and half-cosine fade in.
  core.pushInterleaved(makeConstStereo(512, 0.8, -0.6));
  const fade = renderFrames(core, core.rampFrames + 64);
  assert.equal(core.isPrimed(), true);
  assert.ok(Math.abs(fade.left[0] ?? 1) < 0.01, "fade-in must start near 0 without hard step");
  assert.ok(Math.abs((fade.left[core.rampFrames - 1] ?? 0) - 0.8) < 1e-4, "fade-in must reach target");
  assert.ok(Math.abs((fade.right[core.rampFrames - 1] ?? 0) + 0.6) < 1e-4);
  assert.ok(maxAdjacentDelta(fade.left) < 0.02, "cosine fade-in must have no hard step discontinuity");
});

test("smooth >=5.8ms half-cosine ramps across pause, resume, mute, unmute, and underrun", () => {
  const sr = 48000;
  const core = new ClickFreeWorkletCore({ sampleRate: sr, rampMs: 6.0 });
  const ramp = core.rampFrames;
  assert.ok(ramp >= 279, `expected >= 279 frames (>=5.8ms @ 48kHz), got ${ramp}`);

  // Prime and settle at full DC amplitude 0.75 / -0.5.
  core.pushInterleaved(makeConstStereo(core.prebufferFrames + ramp * 6, 0.75, -0.5));
  const startOut = renderFrames(core, ramp + 128);
  assert.ok(Math.abs((startOut.left[startOut.left.length - 1] ?? 0) - 0.75) < 1e-4);

  // Pause -> smooth cosine fade-out to silence.
  core.setPaused(true);
  const pauseOut = renderFrames(core, ramp + 128);
  assert.ok(Math.abs((pauseOut.left[0] ?? 0) - 0.75) < 0.02, "pause ramp must start continuously from 0.75");
  assert.equal(pauseOut.left[pauseOut.left.length - 1], 0);
  assert.ok(maxAdjacentDelta(pauseOut.left) < 0.02, "pause fade-out must be click-free");

  // Resume -> smooth cosine fade-in back to 0.75.
  core.setPaused(false);
  const resumeOut = renderFrames(core, ramp + 128);
  assert.ok(Math.abs(resumeOut.left[0] ?? 1) < 0.02, "resume ramp must start near 0");
  assert.ok(Math.abs((resumeOut.left[resumeOut.left.length - 1] ?? 0) - 0.75) < 1e-4);
  assert.ok(maxAdjacentDelta(resumeOut.left) < 0.02, "resume fade-in must be click-free");

  // Mute -> smooth cosine fade-out, then unmute -> smooth cosine fade-in.
  core.setMuted(true);
  const muteOut = renderFrames(core, ramp + 64);
  assert.equal(muteOut.left[muteOut.left.length - 1], 0);
  assert.ok(maxAdjacentDelta(muteOut.left) < 0.02, "mute fade-out must be click-free");

  core.setMuted(false);
  const unmuteOut = renderFrames(core, ramp + 64);
  assert.ok(Math.abs((unmuteOut.left[unmuteOut.left.length - 1] ?? 0) - 0.75) < 1e-4);
  assert.ok(maxAdjacentDelta(unmuteOut.left) < 0.02, "unmute fade-in must be click-free");

  // Drain buffer completely to force an underrun: must decay smoothly from last sample pair.
  const remaining = core.getBufferedFrames();
  const underrunOut = renderFrames(core, remaining + ramp + 128);
  assert.equal(core.getUnderrunCount(), 1);
  assert.equal(core.isPrimed(), false);
  const boundaryIdx = remaining;
  assert.ok(
    Math.abs((underrunOut.left[boundaryIdx] ?? 0) - (underrunOut.left[boundaryIdx - 1] ?? 0)) < 0.02,
    "underrun boundary must decay smoothly from last rendered sample",
  );
  assert.equal(underrunOut.left[underrunOut.left.length - 1], 0);
  assert.ok(maxAdjacentDelta(underrunOut.left) < 0.02, "underrun decay must have no hard step");

  // Re-prime after underrun -> smooth cosine fade-in again.
  core.pushInterleaved(makeConstStereo(core.prebufferFrames + ramp + 64, 0.75, -0.5));
  const reprimeOut = renderFrames(core, ramp + 64);
  assert.equal(core.isPrimed(), true);
  assert.ok(Math.abs(reprimeOut.left[0] ?? 1) < 0.02);
  assert.ok(Math.abs((reprimeOut.left[reprimeOut.left.length - 1] ?? 0) - 0.75) < 1e-4);
  assert.ok(maxAdjacentDelta(reprimeOut.left) < 0.02, "re-prime fade-in must be click-free");
});

test("handles ring overflow and wraparound cleanly without corrupting latest samples", () => {
  const core = new ClickFreeWorkletCore({ sampleRate: 48000, capacityMs: 500 });
  const cap = core.capacityFrames;

  // Push > capacity in multiple chunks to force wraparound and overflow.
  core.pushInterleaved(makeConstStereo(Math.floor(cap * 0.75), 0.2, 0.2));
  core.pushInterleaved(makeConstStereo(Math.floor(cap * 0.75), 0.9, -0.9));

  assert.equal(core.getBufferedFrames(), cap);
  assert.ok(core.getOverflowDroppedFrames() > 0);

  // Consume past the ramp and verify the most recent samples are intact.
  const out = renderFrames(core, cap);
  assert.ok(Math.abs((out.left[out.left.length - 1] ?? 0) - 0.9) < 1e-4);
  assert.ok(Math.abs((out.right[out.right.length - 1] ?? 0) + 0.9) < 1e-4);
});

test("controller streams PCM chunks and degrades gracefully when WebAudio is absent", async () => {
  // Headless / missing AudioContext path: zero errors, returns false.
  const headless = createWebAudioWorkletController({ createContext: () => null });
  assert.equal(await headless.start(), false);
  assert.equal(headless.isReady(), false);
  assert.equal(headless.pumpPcm(() => makeConstStereo(128, 0.5, 0.5)), 0);
  headless.destroy();

  // Active AudioWorklet path with mocked AudioContext and AudioWorkletNode.
  const posted: WorkletControlMessage[] = [];
  let loadedModule = "";
  let connected = false;
  let closed = false;
  let reportedSampleRate = 0;

  const mockCtx: AudioContextLike = {
    state: "suspended",
    sampleRate: 48000,
    destination: {},
    audioWorklet: {
      async addModule(url: string) {
        loadedModule = url;
      },
    },
    async resume() {
      // no-op
    },
    async close() {
      closed = true;
    },
  };

  const mockNode: AudioWorkletNodeLike = {
    port: {
      postMessage: (msg: WorkletControlMessage) => {
        posted.push(msg);
      },
    },
    connect: () => {
      connected = true;
    },
    disconnect: () => {
      connected = false;
    },
  };

  const ctrl = createWebAudioWorkletController({
    sampleRate: 48000,
    onSampleRateReady: (hz) => {
      reportedSampleRate = hz;
    },
    createContext: () => mockCtx,
    createNode: () => mockNode,
  });

  assert.equal(await ctrl.start(), true);
  assert.equal(ctrl.isReady(), true);
  assert.equal(ctrl.sampleRate(), 48000);
  assert.equal(reportedSampleRate, 48000);
  assert.equal(loadedModule, "./audio_worklet_processor.js");
  assert.equal(connected, true);

  const pushed = ctrl.pumpPcm(() => makeConstStereo(256, 0.25, -0.25));
  assert.equal(pushed, 256);
  assert.ok(posted.some((m) => m.type === "pcm" && m.samples.length === 512));

  ctrl.setMuted(true);
  ctrl.setPaused(true);
  assert.equal(ctrl.isMuted(), true);
  assert.equal(ctrl.isPaused(), true);
  assert.equal(ctrl.pumpPcm(() => makeConstStereo(128, 0.5, 0.5)), 0, "must not pump while paused");

  ctrl.destroy();
  assert.equal(ctrl.isReady(), false);
  assert.equal(closed, true);
});

test("DRC keeps 60/120/144 Hz jittered rAF producers locked within +/-0.5% with 0 underruns and 0 drops", () => {
  const sr = 48000;
  for (const rafHz of [60, 120, 144]) {
    const core = new ClickFreeWorkletCore({ sampleRate: sr, prebufferMs: 120, capacityMs: 600 });
    // Pre-fill to target prebuffer watermark.
    core.pushInterleaved(makeConstStereo(core.prebufferFrames, 0.35, -0.35));

    const totalOutFrames = sr * 10; // 10 simulated seconds
    const blockSize = 128;
    const consPeriod = blockSize / sr;
    const baseProdPeriod = 1 / rafHz;
    // Slight +0.25% producer crystal skew + deterministic +/-2 ms rAF jitter.
    const framesPerTick = (sr * 1.0025) / rafHz;

    let consTime = 0;
    let prodTime = 0;
    let frameAccum = 0;
    let tickIdx = 0;
    const outL = new Float32Array(blockSize);
    const outR = new Float32Array(blockSize);

    for (let done = 0; done < totalOutFrames; done += blockSize) {
      consTime += consPeriod;
      while (prodTime <= consTime) {
        const jitterSec = ((tickIdx % 5) - 2) * 0.001;
        prodTime += Math.max(0.001, baseProdPeriod + jitterSec);
        tickIdx += 1;
        frameAccum += framesPerTick;
        const n = Math.floor(frameAccum);
        frameAccum -= n;
        if (n > 0) {
          core.pushInterleaved(makeConstStereo(n, 0.35, -0.35));
        }
      }
      core.processBlock(outL, outR);
      const ratio = core.getDrcRatio();
      assert.ok(
        ratio >= 1 - MAX_DRC_SKEW - 1e-6 && ratio <= 1 + MAX_DRC_SKEW + 1e-6,
        `DRC ratio ${ratio} exceeded +/-${MAX_DRC_SKEW} for ${rafHz} Hz producer`,
      );
    }

    assert.equal(core.getUnderrunCount(), 0, `expected 0 underruns at ${rafHz} Hz`);
    assert.equal(core.getOverflowDroppedFrames(), 0, `expected 0 overflow drops at ${rafHz} Hz`);
    assert.ok(
      core.getBufferedFrames() >= Math.floor(core.targetFillFrames * 0.4) &&
        core.getBufferedFrames() <= Math.ceil(core.targetFillFrames * 1.8),
      `fill ${core.getBufferedFrames()} drifted away from target ${core.targetFillFrames} at ${rafHz} Hz`,
    );
  }
});

test("asserts ZERO legacy script processor node usages anywhere in web/*.ts", () => {
  const forbidden = [
    ["Script", "ProcessorNode"].join(""),
    ["create", "ScriptProcessor"].join(""),
  ];
  const tsFiles = readdirSync(WEB_DIR).filter((name) => name.endsWith(".ts"));
  assert.ok(tsFiles.length > 0);
  for (const file of tsFiles) {
    const content = readFileSync(join(WEB_DIR, file), "utf8");
    for (const token of forbidden) {
      assert.equal(content.includes(token), false, `forbidden legacy audio API "${token}" found in web/${file}`);
    }
  }
});
