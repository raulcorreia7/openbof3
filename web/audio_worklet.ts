// Host controller for the dedicated Web AudioWorklet PCM stream.
// Streams stereo float32 chunks from WASM to audio_worklet_processor.js with >=120 ms
// jitter prebuffering and >=5.8 ms half-cosine fade ramps, degrading silently when headless.

import {
  AUDIO_WORKLET_PROCESSOR_NAME,
  DEFAULT_COSINE_RAMP_MS,
  DEFAULT_JITTER_PREBUFFER_MS,
  DEFAULT_RING_CAPACITY_MS,
  type WorkletControlMessage,
} from "./audio_worklet_processor.ts";

export interface AudioWorkletPortLike {
  postMessage(message: WorkletControlMessage, transfer?: Transferable[]): void;
}

export interface AudioWorkletNodeLike {
  readonly port: AudioWorkletPortLike;
  connect(destination: unknown): void;
  disconnect(): void;
}

export interface AudioContextLike {
  readonly state: string;
  readonly sampleRate: number;
  readonly destination: unknown;
  readonly audioWorklet?: {
    addModule(moduleUrl: string): Promise<void>;
  };
  resume(): Promise<void>;
  suspend?(): Promise<void>;
  close(): Promise<void>;
}

export interface WebAudioWorkletOptions {
  sampleRate?: number;
  processorUrl?: string;
  prebufferMs?: number;
  capacityMs?: number;
  rampMs?: number;
  maxDrainFramesPerTick?: number;
  onSampleRateReady?: (sampleRate: number) => void;
  createContext?: (sampleRate: number) => AudioContextLike | null;
  createNode?: (
    ctx: AudioContextLike,
    name: string,
    options: {
      numberOfInputs: number;
      numberOfOutputs: number;
      outputChannelCount: number[];
      processorOptions: {
        sampleRate: number;
        prebufferMs: number;
        capacityMs: number;
        rampMs: number;
      };
    },
  ) => AudioWorkletNodeLike;
}

export interface WebAudioWorkletController {
  start(): Promise<boolean>;
  setPaused(paused: boolean): void;
  setMuted(muted: boolean): void;
  reset(): void;
  pumpPcm(drainFn: (maxFrames: number) => Float32Array | null): number;
  destroy(): void;
  isReady(): boolean;
  isPaused(): boolean;
  isMuted(): boolean;
  sampleRate(): number;
}

type AudioContextCtor = new (options?: { sampleRate?: number }) => AudioContextLike;
type AudioWorkletNodeCtor = new (ctx: AudioContextLike, name: string, options?: unknown) => AudioWorkletNodeLike;

function defaultCreateAudioContext(sampleRate: number): AudioContextLike | null {
  const g = globalThis as unknown as {
    AudioContext?: AudioContextCtor;
    webkitAudioContext?: AudioContextCtor;
  };
  const Ctor = g.AudioContext ?? g.webkitAudioContext;
  if (typeof Ctor !== "function") return null;
  try {
    return new Ctor({ sampleRate });
  } catch {
    try {
      return new Ctor();
    } catch {
      return null;
    }
  }
}

function defaultCreateWorkletNode(ctx: AudioContextLike, name: string, options: unknown): AudioWorkletNodeLike | null {
  const g = globalThis as unknown as { AudioWorkletNode?: AudioWorkletNodeCtor };
  if (typeof g.AudioWorkletNode !== "function") return null;
  return new g.AudioWorkletNode(ctx, name, options);
}

export function createWebAudioWorkletController(options: WebAudioWorkletOptions = {}): WebAudioWorkletController {
  const targetRate = Math.max(8000, Math.floor(options.sampleRate ?? 48000));
  const processorUrl = options.processorUrl ?? "./audio_worklet_processor.js";
  const prebufferMs = options.prebufferMs ?? DEFAULT_JITTER_PREBUFFER_MS;
  const capacityMs = options.capacityMs ?? DEFAULT_RING_CAPACITY_MS;
  const rampMs = options.rampMs ?? DEFAULT_COSINE_RAMP_MS;
  const maxDrainFrames = Math.max(256, Math.floor(options.maxDrainFramesPerTick ?? 4096));

  let ctx: AudioContextLike | null = null;
  let node: AudioWorkletNodeLike | null = null;
  let initPromise: Promise<boolean> | null = null;
  let activeSampleRate = targetRate;
  let ready = false;
  let destroyed = false;
  let paused = false;
  let muted = false;

  function postControl(msg: WorkletControlMessage): void {
    if (!node || destroyed) return;
    try {
      node.port.postMessage(msg);
    } catch {
      // Ignore port errors during teardown.
    }
  }

  async function initialize(): Promise<boolean> {
    if (destroyed) return false;
    if (ready && ctx && node) {
      if (ctx.state === "suspended") {
        try {
          await ctx.resume();
        } catch {
          return false;
        }
      }
      return true;
    }

    const createCtx = options.createContext ?? defaultCreateAudioContext;
    const audioCtx = createCtx(targetRate);
    if (!audioCtx || !audioCtx.audioWorklet || typeof audioCtx.audioWorklet.addModule !== "function") {
      return false;
    }

    try {
      await audioCtx.audioWorklet.addModule(processorUrl);
      if (destroyed) {
        await audioCtx.close().catch(() => undefined);
        return false;
      }

      const actualSampleRate = audioCtx.sampleRate || targetRate;
      const nodeOptions = {
        numberOfInputs: 0,
        numberOfOutputs: 1,
        outputChannelCount: [2],
        processorOptions: {
          sampleRate: actualSampleRate,
          prebufferMs,
          capacityMs,
          rampMs,
        },
      };
      const createdNode = options.createNode
        ? options.createNode(audioCtx, AUDIO_WORKLET_PROCESSOR_NAME, nodeOptions)
        : defaultCreateWorkletNode(audioCtx, AUDIO_WORKLET_PROCESSOR_NAME, nodeOptions);
      if (!createdNode) {
        await audioCtx.close().catch(() => undefined);
        return false;
      }

      createdNode.connect(audioCtx.destination);
      ctx = audioCtx;
      node = createdNode;
      activeSampleRate = actualSampleRate;
      ready = true;
      options.onSampleRateReady?.(actualSampleRate);
      postControl({ type: "pause", paused });
      postControl({ type: "mute", muted });

      if (audioCtx.state === "suspended") {
        await audioCtx.resume().catch(() => undefined);
      }
      return true;
    } catch {
      await audioCtx.close().catch(() => undefined);
      return false;
    }
  }

  return {
    start(): Promise<boolean> {
      if (destroyed) return Promise.resolve(false);
      if (!initPromise) {
        initPromise = initialize().then((ok) => {
          if (!ok) initPromise = null;
          return ok;
        });
      }
      return initPromise;
    },

    setPaused(nextPaused: boolean): void {
      paused = nextPaused;
      postControl({ type: "pause", paused });
      if (!paused && ctx && ctx.state === "suspended") {
        void ctx.resume().catch(() => undefined);
      }
    },

    setMuted(nextMuted: boolean): void {
      muted = nextMuted;
      postControl({ type: "mute", muted });
    },

    reset(): void {
      postControl({ type: "reset" });
    },

    pumpPcm(drainFn: (maxFrames: number) => Float32Array | null): number {
      if (!ready || !node || destroyed || paused) return 0;
      const samples = drainFn(maxDrainFrames);
      if (!samples || samples.length < 2) return 0;
      try {
        node.port.postMessage({ type: "pcm", samples }, [samples.buffer]);
        return Math.floor(samples.length / 2);
      } catch {
        return 0;
      }
    },

    destroy(): void {
      if (destroyed) return;
      destroyed = true;
      ready = false;
      initPromise = null;
      if (node) {
        try {
          node.port.postMessage({ type: "reset" });
          node.disconnect();
        } catch {
          // Ignore teardown errors.
        }
        node = null;
      }
      if (ctx) {
        const closing = ctx;
        ctx = null;
        void closing.close().catch(() => undefined);
      }
    },

    isReady: () => ready && !destroyed,
    isPaused: () => paused,
    isMuted: () => muted,
    sampleRate: () => activeSampleRate,
  };
}
