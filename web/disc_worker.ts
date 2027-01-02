// The retail scheduler and its VFS are synchronous. Keep both off the Studio event loop.
declare function importScripts(...urls: string[]): void;
declare class FileReaderSync {
  readAsArrayBuffer(blob: Blob): ArrayBuffer;
}
declare function createEngine(options: {
  canvas: OffscreenCanvas;
  readDiscRange(offset: number, length: number): Uint8Array;
}): Promise<Parameters<typeof import("./wasm_host.ts").bindWasmModule>[0]>;

importScripts("./host_web.js");

type DiscHost = import("./wasm_host.ts").WebHostBindings;
let discHost: DiscHost | undefined;
let presenter: import("./webgpu_presenter.ts").WebGpuFramePresenter | null = null;
let playable = false;

function present(host: DiscHost): void {
  if (presenter && !host.renderToWebGpu(presenter)) throw new Error("Disc frame presentation failed");
}

function applyDisplay(host: DiscHost, settings: Record<string, string | boolean>) {
  const message = { ...settings, type: "embed:apply-settings" };
  return JSON.parse(host.dispatchEmbed(JSON.stringify(message)));
}

interface Playback {
  serial: number;
  action: "advance" | "pause" | "reset";
  ticks: number;
  mask: number;
  sampleRate: number;
  mute: boolean;
}

function play(host: DiscHost, frame: Playback): void {
  if (frame.action === "advance") {
    if (!Number.isInteger(frame.ticks) || frame.ticks < 1 || frame.ticks > 8 ||
        !Number.isInteger(frame.mask) || frame.mask < 0 || frame.mask > 0xffffffff) {
      throw new Error("Invalid player frame");
    }
    host.setPaused(false);
    host.setMuted(frame.mute);
    host.setOutputSampleRate(frame.sampleRate);
    host.pushInput(frame.mask);
    host.stepTicks(frame.ticks);
    present(host);
  } else {
    host.pushInput(0);
    host.setPaused(true);
    if (frame.action === "reset") {
      host.reset();
      present(host);
    } else if (frame.action !== "pause") throw new Error("Invalid player control");
  }
  const samples = host.drainPcm();
  const pcm = frame.mute || frame.action !== "advance" ? null : samples;
  const status = JSON.parse(host.statusJson());
  self.postMessage({ ok: true, serial: frame.serial, status, pcm }, { transfer: pcm ? [pcm.buffer] : [] });
}
self.onmessage = async ({ data }: MessageEvent) => {
  try {
    if (data.image instanceof Blob) {
      const image = data.image;
      const canvas: OffscreenCanvas = data.canvas;
      const reader = new FileReaderSync();
      const { bindWasmModule } = await import("./wasm_host.ts");
      playable = data.live === true;
      if (data.backend === "webgpu") {
        const { probeWebGpuBackend } = await import("./webgpu_presenter.ts");
        const nav = navigator as Navigator & { gpu?: import("./webgpu_presenter.ts").WebGpuInterfaceLike };
        const selected = await probeWebGpuBackend({
          gpu: nav.gpu,
          canvas: canvas as unknown as import("./webgpu_presenter.ts").WebGpuCanvasLike,
        });
        if (!selected.presenter) throw new Error("WebGPU unavailable. Choose WebGL2 and reopen the track.");
        presenter = selected.presenter;
      }
      const raw = await createEngine({
        // The native host binds a GL context during initialization. Keep the WebGPU surface exclusive.
        canvas: presenter ? new OffscreenCanvas(1, 1) : canvas,
        readDiscRange(offset, length) {
          return new Uint8Array(reader.readAsArrayBuffer(image.slice(offset, offset + length)));
        },
      });
      const host = bindWasmModule(raw);
      host.init(canvas.width, canvas.height);
      host.setMuted(true);
      host.setPaused(true);
      if (presenter) host.setBackend("webgpu", true);
      else if (JSON.parse(host.statusJson()).driver !== "webgl2") throw new Error("Offscreen WebGL2 is unavailable");
      if (raw._host_web_mount_disc_image?.(image.size) !== 1) throw new Error("Cannot mount this data track");
      discHost = host;
      if (playable) {
        if (data.settings) applyDisplay(host, data.settings);
        present(host);
        self.postMessage({ ok: true, status: JSON.parse(host.statusJson()) });
      } else self.postMessage({ ok: true, mounted: 1, discImage: true, fallback: false });
      return;
    }
    if (!discHost) throw new Error("No disc mounted");
    if (playable && data.action === "display") {
      const display = applyDisplay(discHost, data.settings);
      present(discHost);
      self.postMessage({ ok: true, serial: data.serial, display, status: JSON.parse(discHost.statusJson()) });
      return;
    }
    if (playable) return play(discHost, data);
    if (typeof data.json !== "string") throw new Error("Expected paused preview");
    const result = JSON.parse(discHost.dispatchEmbed(data.json));
    if (result.ok) present(discHost);
    self.postMessage(result);
  } catch (error) {
    self.postMessage({ ok: false, error: error instanceof Error ? error.message : "Disc preview failed" });
  }
};
