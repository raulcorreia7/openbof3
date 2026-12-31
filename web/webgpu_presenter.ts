// WebGPU/WGSL frame presenter with a clean WebGL2 fallback selection.
import type { RendererKind } from "./sources_loader.ts";

interface WebGpuCompilationMessageLike {
  type: "error" | "warning" | "info" | string;
  message: string;
}

interface WebGpuShaderModuleLike {
  getCompilationInfo?: () => Promise<{ messages: readonly WebGpuCompilationMessageLike[] }>;
}

interface WebGpuBufferLike {
  size: number;
  destroy(): void;
}

interface WebGpuRenderPassEncoderLike {
  setPipeline(pipeline: unknown): void;
  setVertexBuffer(slot: number, buffer: WebGpuBufferLike): void;
  draw(vertexCount: number, instanceCount?: number, firstVertex?: number, firstInstance?: number): void;
  end(): void;
}

interface WebGpuCommandEncoderLike {
  beginRenderPass(desc: {
    colorAttachments: Array<{
      view: unknown;
      loadOp: "clear" | "load";
      storeOp: "store" | "discard";
      clearValue: { r: number; g: number; b: number; a: number };
    }>;
  }): WebGpuRenderPassEncoderLike;
  finish(): unknown;
}

interface WebGpuQueueLike {
  writeBuffer(
    buffer: WebGpuBufferLike,
    bufferOffset: number,
    data: ArrayBufferView | ArrayBufferLike,
    dataOffset?: number,
    size?: number,
  ): void;
  submit(commandBuffers: readonly unknown[]): void;
}

interface WebGpuDeviceLike {
  queue: WebGpuQueueLike;
  createShaderModule(desc: { code: string; label?: string }): WebGpuShaderModuleLike;
  createRenderPipeline(desc: unknown): unknown;
  createBuffer(desc: { size: number; usage: number; label?: string }): WebGpuBufferLike;
  createCommandEncoder(desc?: { label?: string }): WebGpuCommandEncoderLike;
}

interface WebGpuAdapterLike {
  requestDevice(): Promise<WebGpuDeviceLike | null>;
}

interface WebGpuContextLike {
  configure(config: { device: WebGpuDeviceLike; format: string; alphaMode: "opaque" | "premultiplied" }): void;
  getCurrentTexture(): { createView(): unknown };
}

export interface WebGpuInterfaceLike {
  requestAdapter(options?: { powerPreference?: "high-performance" | "low-power" }): Promise<WebGpuAdapterLike | null>;
  getPreferredCanvasFormat(): string;
}

export interface WebGpuCanvasLike {
  getContext(contextId: "webgpu"): WebGpuContextLike | null;
}

export type ClearColor = readonly [number, number, number, number];

export interface WebGpuFramePresenter {
  readonly format: string;
  readonly wgslSource: string;
  render(
    vertices: Float32Array,
    vertexCount: number,
    clearColor: ClearColor,
    batches?: Uint32Array,
  ): boolean;
  destroy(): void;
}

export interface WebGraphicsBackendSelection {
  backend: RendererKind;
  wgslReady: boolean;
  presenter: WebGpuFramePresenter | null;
  reason: string;
}

// Matches hosts/web/main.cpp WebVertex (pos: vec3<f32> @ 0, color: vec4<f32> @ 12, stride 28 bytes).
export const WEB_VERTEX_FLOATS = 7;
const WEB_VERTEX_STRIDE_BYTES = 28;
const GPUBUFFER_USAGE_VERTEX = 0x0020;
const GPUBUFFER_USAGE_COPY_DST = 0x0008;

export const DEFAULT_WEBGPU_SCENE_WGSL = `
struct VertexIn {
  @location(0) pos: vec3<f32>,
  @location(1) color: vec4<f32>,
};

struct VertexOut {
  @builtin(position) clip_pos: vec4<f32>,
  @location(0) color: vec4<f32>,
};

@vertex
fn vs_main(input: VertexIn) -> VertexOut {
  var out: VertexOut;
  out.clip_pos = vec4<f32>(input.pos, 1.0);
  out.color = input.color;
  return out;
}

@fragment
fn fs_main(input: VertexOut) -> @location(0) vec4<f32> {
  return input.color;
}
`;

interface ProbeOptions {
  preferredRenderer?: RendererKind | "auto";
  gpu?: WebGpuInterfaceLike | null;
  canvas?: WebGpuCanvasLike | null;
  wgslSource?: string;
}

interface WebGpuTarget {
  device: WebGpuDeviceLike;
  context: WebGpuContextLike;
  format: string;
}

class ProbeFallback extends Error {}

function fallback(reason: string, backend: RendererKind = "webgl2"): WebGraphicsBackendSelection {
  return { backend, wgslReady: false, presenter: null, reason };
}

function required<T>(value: T | null | undefined, reason: string): T {
  if (value === null || value === undefined) throw new ProbeFallback(reason);
  return value;
}

async function acquireTarget(gpu: WebGpuInterfaceLike, canvas: WebGpuCanvasLike): Promise<WebGpuTarget> {
  const adapter = required(await gpu.requestAdapter({ powerPreference: "high-performance" }), "no-webgpu-adapter");
  const device = required(await adapter.requestDevice(), "no-webgpu-device");
  const context = required(canvas.getContext("webgpu"), "no-webgpu-context");
  const format = gpu.getPreferredCanvasFormat();
  context.configure({ device, format, alphaMode: "opaque" });
  return { device, context, format };
}

async function compileSceneShader(device: WebGpuDeviceLike, code: string): Promise<WebGpuShaderModuleLike> {
  const shaderModule = device.createShaderModule({ code, label: "engine_web_scene_wgsl" });
  const info = shaderModule.getCompilationInfo ? await shaderModule.getCompilationInfo() : { messages: [] };
  const firstErr = info.messages.find((m) => m.type === "error");
  if (firstErr) throw new ProbeFallback(`wgsl-compile-error:${firstErr.message}`);
  return shaderModule;
}

interface BlendSpec {
  readonly label: string;
  readonly color: { srcFactor: string; dstFactor: string; operation: string };
  readonly alpha: { srcFactor: string; dstFactor: string; operation: string };
}

// 0=Alpha, 1=Additive, 2=Subtractive, 3=QuarterAdditive (matches host_web ABR blend modes).
const BLEND_SPECS: readonly BlendSpec[] = [
  {
    label: "alpha",
    color: { srcFactor: "src-alpha", dstFactor: "one-minus-src-alpha", operation: "add" },
    alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
  },
  {
    label: "additive",
    color: { srcFactor: "src-alpha", dstFactor: "one", operation: "add" },
    alpha: { srcFactor: "zero", dstFactor: "one", operation: "add" },
  },
  {
    label: "subtractive",
    color: { srcFactor: "src-alpha", dstFactor: "one", operation: "reverse-subtract" },
    alpha: { srcFactor: "zero", dstFactor: "one", operation: "add" },
  },
  {
    label: "quarter_additive",
    color: { srcFactor: "src-alpha", dstFactor: "one", operation: "add" },
    alpha: { srcFactor: "zero", dstFactor: "one", operation: "add" },
  },
];

function createBlendPipeline(
  device: WebGpuDeviceLike,
  shaderModule: WebGpuShaderModuleLike,
  format: string,
  spec: BlendSpec,
): unknown {
  return device.createRenderPipeline({
    label: `engine_web_scene_pipeline_${spec.label}`,
    layout: "auto",
    vertex: {
      module: shaderModule,
      entryPoint: "vs_main",
      buffers: [
        {
          arrayStride: WEB_VERTEX_STRIDE_BYTES,
          attributes: [
            { shaderLocation: 0, offset: 0, format: "float32x3" },
            { shaderLocation: 1, offset: 12, format: "float32x4" },
          ],
        },
      ],
    },
    fragment: {
      module: shaderModule,
      entryPoint: "fs_main",
      targets: [{ format, blend: { color: spec.color, alpha: spec.alpha } }],
    },
    primitive: { topology: "triangle-list", cullMode: "none" },
  });
}

function createScenePipelines(
  device: WebGpuDeviceLike,
  shaderModule: WebGpuShaderModuleLike,
  format: string,
): readonly unknown[] {
  return BLEND_SPECS.map((spec) => createBlendPipeline(device, shaderModule, format, spec));
}

function drawBatches(
  pass: WebGpuRenderPassEncoderLike,
  pipelines: readonly unknown[],
  vertexCount: number,
  batches?: Uint32Array,
): void {
  if (!batches || batches.length < 3) {
    pass.setPipeline(pipelines[0]);
    pass.draw(vertexCount, 1, 0, 0);
    return;
  }
  let boundMode = -1;
  for (let i = 0; i + 2 < batches.length; i += 3) {
    const first = batches[i] ?? 0;
    const count = batches[i + 1] ?? 0;
    const mode = batches[i + 2] ?? 0;
    if (count === 0) continue;
    const clamped = mode < pipelines.length ? mode : 0;
    if (clamped !== boundMode) {
      pass.setPipeline(pipelines[clamped]);
      boundMode = clamped;
    }
    pass.draw(count, 1, first, 0);
  }
}

function createFramePresenter(
  target: WebGpuTarget,
  pipelines: readonly unknown[],
  wgslSource: string,
): WebGpuFramePresenter {
  const { device, context, format } = target;
  let vertexBuffer: WebGpuBufferLike | null = null;
  let vertexBufferBytes = 0;

  const ensureVertexBuffer = (byteLength: number): WebGpuBufferLike => {
    if (vertexBuffer && byteLength <= vertexBufferBytes) return vertexBuffer;
    vertexBuffer?.destroy();
    const alignedBytes = Math.max(4096, Math.ceil(byteLength / 256) * 256);
    vertexBuffer = device.createBuffer({
      size: alignedBytes,
      usage: GPUBUFFER_USAGE_VERTEX | GPUBUFFER_USAGE_COPY_DST,
      label: "engine_web_frame_vb",
    });
    vertexBufferBytes = alignedBytes;
    return vertexBuffer;
  };

  const upload = (vertices: Float32Array, vertexCount: number): WebGpuBufferLike | null => {
    const byteLength = vertexCount * WEB_VERTEX_STRIDE_BYTES;
    if (byteLength <= 0) return null;
    const buffer = ensureVertexBuffer(byteLength);
    const copyBytes = Math.min(byteLength, vertices.byteLength);
    const byteView = new Uint8Array(vertices.buffer, vertices.byteOffset, copyBytes);
    device.queue.writeBuffer(buffer, 0, byteView, 0, copyBytes);
    return buffer;
  };

  return {
    format,
    wgslSource,
    render(vertices: Float32Array, vertexCount: number, clearColor: ClearColor, batches?: Uint32Array): boolean {
      const buffer = upload(vertices, vertexCount);
      const encoder = device.createCommandEncoder({ label: "engine_web_frame" });
      const pass = encoder.beginRenderPass({
        colorAttachments: [
          {
            view: context.getCurrentTexture().createView(),
            loadOp: "clear",
            storeOp: "store",
            clearValue: { r: clearColor[0], g: clearColor[1], b: clearColor[2], a: clearColor[3] },
          },
        ],
      });
      if (buffer) {
        pass.setVertexBuffer(0, buffer);
        drawBatches(pass, pipelines, vertexCount, batches);
      }
      pass.end();
      device.queue.submit([encoder.finish()]);
      return true;
    },
    destroy(): void {
      vertexBuffer?.destroy();
      vertexBuffer = null;
      vertexBufferBytes = 0;
    },
  };
}

async function buildWebGpuSelection(
  gpu: WebGpuInterfaceLike,
  canvas: WebGpuCanvasLike,
  wgslSource: string,
): Promise<WebGraphicsBackendSelection> {
  try {
    const target = await acquireTarget(gpu, canvas);
    const shaderModule = await compileSceneShader(target.device, wgslSource);
    const pipelines = createScenePipelines(target.device, shaderModule, target.format);
    const presenter = createFramePresenter(target, pipelines, wgslSource);
    return { backend: "webgpu", wgslReady: true, presenter, reason: "webgpu-wgsl" };
  } catch (err) {
    if (err instanceof ProbeFallback) return fallback(err.message);
    const msg = err instanceof Error ? err.message : String(err);
    return fallback(`webgpu-fallback:${msg}`);
  }
}

export async function probeWebGpuBackend(options: ProbeOptions): Promise<WebGraphicsBackendSelection> {
  const preferred = options.preferredRenderer ?? "auto";
  if (preferred === "webgl2" || preferred === "null") {
    return fallback(`requested-${preferred}`, preferred);
  }
  const gpu = options.gpu ?? null;
  const canvas = options.canvas ?? null;
  if (!gpu || !canvas) return fallback("webgpu-unavailable");
  return buildWebGpuSelection(gpu, canvas, options.wgslSource ?? DEFAULT_WEBGPU_SCENE_WGSL);
}
