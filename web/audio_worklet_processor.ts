// Dedicated AudioWorkletProcessor stereo PCM ring buffer with >=120 ms jitter prebuffer
// and >=5.8 ms half-cosine fade ramps across start, pause, resume, mute, unmute, and underrun.

export const MIN_COSINE_RAMP_MS = 5.8;
export const DEFAULT_COSINE_RAMP_MS = 6.0;
export const MIN_JITTER_PREBUFFER_MS = 120;
export const DEFAULT_JITTER_PREBUFFER_MS = 120;
export const MIN_RING_CAPACITY_MS = 500;
export const DEFAULT_RING_CAPACITY_MS = 600;
export const AUDIO_WORKLET_PROCESSOR_NAME = "openbof-pcm-processor";

export interface WorkletCoreConfig {
  sampleRate?: number;
  prebufferMs?: number;
  capacityMs?: number;
  rampMs?: number;
}

export type WorkletControlMessage =
  | { type: "pcm"; samples: Float32Array }
  | { type: "pause"; paused: boolean }
  | { type: "mute"; muted: boolean }
  | { type: "reset" };

export function computeHalfCosineFadeIn(t: number): number {
  const clamped = t <= 0 ? 0 : t >= 1 ? 1 : t;
  return 0.5 * (1 - Math.cos(Math.PI * clamped));
}

export function computeHalfCosineFadeOut(t: number): number {
  const clamped = t <= 0 ? 0 : t >= 1 ? 1 : t;
  return 0.5 * (1 + Math.cos(Math.PI * clamped));
}

export function computeRampFrames(sampleRateHz: number, rampMs = DEFAULT_COSINE_RAMP_MS): number {
  const sr = Math.max(1, Math.floor(sampleRateHz));
  const clampedMs = Math.max(MIN_COSINE_RAMP_MS, rampMs);
  return Math.max(1, Math.ceil((sr * clampedMs) / 1000));
}

export class ClickFreeWorkletCore {
  readonly sampleRate: number;
  readonly capacityFrames: number;
  readonly prebufferFrames: number;
  readonly rampFrames: number;

  private readonly ring: Float32Array;
  private readIndex = 0;
  private writeIndex = 0;
  private bufferedFrames = 0;

  private primed = false;
  private paused = false;
  private muted = false;

  private currentGain = 0;
  private startGain = 0;
  private targetGain = 0;
  private rampPos = 0;
  private ramping = false;

  private decayActive = false;
  private decayPos = 0;
  private decayLeft = 0;
  private decayRight = 0;
  private lastLeft = 0;
  private lastRight = 0;

  private underrunCount = 0;
  private overflowDroppedFrames = 0;

  constructor(config: WorkletCoreConfig = {}) {
    this.sampleRate = Math.max(8000, Math.floor(config.sampleRate ?? 48000));
    const prebufferMs = Math.max(MIN_JITTER_PREBUFFER_MS, config.prebufferMs ?? DEFAULT_JITTER_PREBUFFER_MS);
    const capacityMs = Math.max(MIN_RING_CAPACITY_MS, config.capacityMs ?? DEFAULT_RING_CAPACITY_MS, prebufferMs * 2);
    this.prebufferFrames = Math.ceil((this.sampleRate * prebufferMs) / 1000);
    this.capacityFrames = Math.max(this.prebufferFrames + 128, Math.ceil((this.sampleRate * capacityMs) / 1000));
    this.rampFrames = computeRampFrames(this.sampleRate, config.rampMs ?? DEFAULT_COSINE_RAMP_MS);
    this.ring = new Float32Array(this.capacityFrames * 2);
  }

  getBufferedFrames(): number {
    return this.bufferedFrames;
  }

  isPrimed(): boolean {
    return this.primed;
  }

  getUnderrunCount(): number {
    return this.underrunCount;
  }

  getOverflowDroppedFrames(): number {
    return this.overflowDroppedFrames;
  }

  getCurrentGain(): number {
    return this.currentGain;
  }

  pushInterleaved(samples: Float32Array): number {
    const frames = Math.floor(samples.length / 2);
    if (frames <= 0) return 0;

    let startFrame = 0;
    if (frames >= this.capacityFrames) {
      const skipped = frames - this.capacityFrames + this.bufferedFrames;
      this.overflowDroppedFrames += skipped;
      startFrame = frames - this.capacityFrames;
      this.readIndex = 0;
      this.writeIndex = 0;
      this.bufferedFrames = 0;
    } else if (this.bufferedFrames + frames > this.capacityFrames) {
      const drop = this.bufferedFrames + frames - this.capacityFrames;
      this.readIndex = (this.readIndex + drop) % this.capacityFrames;
      this.bufferedFrames -= drop;
      this.overflowDroppedFrames += drop;
    }

    for (let i = startFrame; i < frames; i += 1) {
      const dst = this.writeIndex * 2;
      const src = i * 2;
      this.ring[dst] = samples[src] ?? 0;
      this.ring[dst + 1] = samples[src + 1] ?? 0;
      this.writeIndex = (this.writeIndex + 1) % this.capacityFrames;
      this.bufferedFrames += 1;
    }
    return frames - startFrame;
  }

  setPaused(paused: boolean): void {
    if (this.paused === paused) return;
    this.paused = paused;
    this.updateGainTarget();
  }

  setMuted(muted: boolean): void {
    if (this.muted === muted) return;
    this.muted = muted;
    this.updateGainTarget();
  }

  reset(): void {
    this.readIndex = 0;
    this.writeIndex = 0;
    this.bufferedFrames = 0;
    this.primed = false;
    if (Math.abs(this.lastLeft) > 1e-7 || Math.abs(this.lastRight) > 1e-7) {
      this.beginUnderrunDecay();
    } else {
      this.currentGain = 0;
      this.startGain = 0;
      this.targetGain = 0;
      this.rampPos = 0;
      this.ramping = false;
      this.decayActive = false;
      this.decayPos = 0;
      this.lastLeft = 0;
      this.lastRight = 0;
    }
  }

  handleMessage(msg: WorkletControlMessage): void {
    if (msg.type === "pcm") {
      this.pushInterleaved(msg.samples);
    } else if (msg.type === "pause") {
      this.setPaused(msg.paused);
    } else if (msg.type === "mute") {
      this.setMuted(msg.muted);
    } else if (msg.type === "reset") {
      this.reset();
    }
  }

  processBlock(outLeft: Float32Array, outRight: Float32Array): void {
    const frames = Math.min(outLeft.length, outRight.length);
    for (let i = 0; i < frames; i += 1) {
      if (!this.primed) {
        if (!this.paused && !this.muted && this.bufferedFrames >= this.prebufferFrames) {
          this.primed = true;
          this.decayActive = false;
          this.triggerRampTo(1);
        } else {
          this.writeUnderrunOrSilence(outLeft, outRight, i);
          continue;
        }
      }

      if (this.paused || this.muted) {
        if (!this.ramping && this.currentGain <= 1e-6) {
          outLeft[i] = 0;
          outRight[i] = 0;
          this.lastLeft = 0;
          this.lastRight = 0;
          continue;
        }
        if (this.bufferedFrames === 0) {
          this.beginUnderrunDecay();
          this.writeUnderrunOrSilence(outLeft, outRight, i);
          continue;
        }
      }

      if (this.bufferedFrames === 0) {
        this.underrunCount += 1;
        this.primed = false;
        this.beginUnderrunDecay();
        this.writeUnderrunOrSilence(outLeft, outRight, i);
        continue;
      }

      const src = this.readIndex * 2;
      const rawL = this.ring[src] ?? 0;
      const rawR = this.ring[src + 1] ?? 0;
      this.readIndex = (this.readIndex + 1) % this.capacityFrames;
      this.bufferedFrames -= 1;

      const gain = this.nextGain();
      const l = rawL * gain;
      const r = rawR * gain;
      outLeft[i] = l;
      outRight[i] = r;
      this.lastLeft = l;
      this.lastRight = r;
    }
  }

  private updateGainTarget(): void {
    const silenced = this.paused || this.muted;
    if (silenced) {
      this.triggerRampTo(0);
    } else if (this.primed) {
      this.triggerRampTo(1);
    }
  }

  private triggerRampTo(target: number): void {
    const clamped = target <= 0 ? 0 : target >= 1 ? 1 : target;
    if (Math.abs(clamped - this.targetGain) <= 1e-6) return;
    this.startGain = this.currentGain;
    this.targetGain = clamped;
    this.rampPos = 0;
    this.ramping = Math.abs(this.targetGain - this.startGain) > 1e-6;
    if (!this.ramping) this.currentGain = this.targetGain;
  }

  private nextGain(): number {
    if (!this.ramping) return this.currentGain;
    this.rampPos += 1;
    if (this.rampPos >= this.rampFrames) {
      this.currentGain = this.targetGain;
      this.ramping = false;
      return this.currentGain;
    }
    const t = this.rampPos / this.rampFrames;
    this.currentGain = this.startGain + (this.targetGain - this.startGain) * computeHalfCosineFadeIn(t);
    return this.currentGain;
  }

  private beginUnderrunDecay(): void {
    this.decayLeft = this.lastLeft;
    this.decayRight = this.lastRight;
    this.decayPos = 0;
    this.decayActive = Math.abs(this.decayLeft) > 1e-7 || Math.abs(this.decayRight) > 1e-7;
    this.currentGain = 0;
    this.startGain = 0;
    this.targetGain = 0;
    this.rampPos = 0;
    this.ramping = false;
    if (!this.decayActive) {
      this.lastLeft = 0;
      this.lastRight = 0;
    }
  }

  private writeUnderrunOrSilence(outLeft: Float32Array, outRight: Float32Array, index: number): void {
    if (this.decayActive && this.decayPos < this.rampFrames) {
      this.decayPos += 1;
      const weight = computeHalfCosineFadeOut(this.decayPos / this.rampFrames);
      const l = this.decayLeft * weight;
      const r = this.decayRight * weight;
      outLeft[index] = l;
      outRight[index] = r;
      this.lastLeft = l;
      this.lastRight = r;
      if (this.decayPos >= this.rampFrames) {
        this.decayActive = false;
        this.lastLeft = 0;
        this.lastRight = 0;
      }
      return;
    }
    outLeft[index] = 0;
    outRight[index] = 0;
    this.lastLeft = 0;
    this.lastRight = 0;
    this.decayActive = false;
  }
}

interface WorkletProcessorPortLike {
  onmessage: ((event: { data: WorkletControlMessage }) => void) | null;
}

interface WorkletProcessorBaseCtor {
  new (): {
    readonly port: WorkletProcessorPortLike;
  };
}

interface WorkletGlobalScopeLike {
  sampleRate?: number;
  AudioWorkletProcessor?: WorkletProcessorBaseCtor;
  registerProcessor?: (name: string, processorCtor: unknown) => void;
}

const workletScope = globalThis as unknown as WorkletGlobalScopeLike;

if (typeof workletScope.AudioWorkletProcessor === "function" && typeof workletScope.registerProcessor === "function") {
  const BaseProcessor = workletScope.AudioWorkletProcessor;
  class OpenBofPcmWorkletProcessor extends BaseProcessor {
    private readonly core: ClickFreeWorkletCore;

    constructor(options?: { processorOptions?: WorkletCoreConfig }) {
      super();
      const opts = options?.processorOptions ?? {};
      const sr = opts.sampleRate ?? workletScope.sampleRate ?? 48000;
      this.core = new ClickFreeWorkletCore({ ...opts, sampleRate: sr });
      this.port.onmessage = (event) => {
        if (event?.data && typeof event.data.type === "string") {
          this.core.handleMessage(event.data);
        }
      };
    }

    process(_inputs: Float32Array[][], outputs: Float32Array[][]): boolean {
      const output = outputs[0];
      if (!output || output.length === 0) return true;
      const left = output[0];
      if (!left) return true;
      const right = output[1] ?? left;
      this.core.processBlock(left, right);
      return true;
    }
  }

  workletScope.registerProcessor(AUDIO_WORKLET_PROCESSOR_NAME, OpenBofPcmWorkletProcessor);
}
