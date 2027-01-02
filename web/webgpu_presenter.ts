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

interface WebGpuTextureLike {
  createView(): unknown;
  destroy(): void;
}

interface WebGpuPipelineLike {
  getBindGroupLayout?(index: number): unknown;
}

interface WebGpuRenderPassEncoderLike {
  setScissorRect(x: number, y: number, width: number, height: number): void;
  setPipeline(pipeline: unknown): void;
  setVertexBuffer(slot: number, buffer: WebGpuBufferLike): void;
  setBindGroup?(index: number, group: unknown): void;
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
  writeTexture?(
    destination: { texture: WebGpuTextureLike },
    data: Uint8Array,
    layout: { bytesPerRow: number },
    size: { width: number; height: number },
  ): void;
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
  createRenderPipeline(desc: unknown): WebGpuPipelineLike;
  createTexture?(desc: unknown): WebGpuTextureLike;
  createSampler?(desc: unknown): unknown;
  createBindGroup?(desc: unknown): unknown;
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

export interface WebSampledFrame {
  scissor?: Uint32Array;
  lighting?: Float32Array;
  draws: Uint32Array;
  textures: Uint32Array;
  heap: Uint8Array;
}

export interface WebGpuFramePresenter {
  readonly format: string;
  readonly wgslSource: string;
  render(
    vertices: Float32Array,
    vertexCount: number,
    clearColor: ClearColor,
    batches?: Uint32Array | WebSampledFrame,
  ): boolean;
  destroy(): void;
}

export interface WebGraphicsBackendSelection {
  backend: RendererKind;
  wgslReady: boolean;
  presenter: WebGpuFramePresenter | null;
  reason: string;
}

// The original color stream stays available to earlier hosts.
export const WEB_VERTEX_FLOATS = 7;
export const WEB_SAMPLED_FLOATS = 10;
export const WEB_LIT_FLOATS = WEB_SAMPLED_FLOATS + 4;
const WEB_LIGHT_LIMIT = 8;
const WEB_LIGHT_ROWS = 1 + WEB_LIGHT_LIMIT * 2;
export const WEB_LIGHT_FLOATS = WEB_LIGHT_ROWS * 4;
export const WEB_DRAW_WORDS = 5;
export const WEB_TEXTURE_WORDS = 6;
const WEB_TEXTURE_LINEAR = 1;
const WEB_TEXTURE_REPEAT = 2;
const WEB_TEXTURE_INDEXED = 4;
const WEB_TEXTURE_OCCLUDERS = 8;
const GPU_TEXTURE_COPY_DST = 0x02;
const GPU_TEXTURE_BINDING = 0x04;
const SCENE = { color: 0, solid: 1, image: 2, indexed: 3, lit: 4 } as const;
const GPUBUFFER_USAGE_UNIFORM = 0x0040;
const GPUBUFFER_USAGE_VERTEX = 0x0020;
const GPUBUFFER_USAGE_COPY_DST = 0x0008;

const WEBGPU_MESH_LIGHTING_WGSL = `
@group(0) @binding(4) var occluders: texture_2d<f32>;

// Follow the receiver-to-source segment in reciprocal view depth, as in ao_shadow_maps.slang.
fn localVisibility(receiver: vec3<f32>, lamp: vec3<f32>, index: i32, view: vec4<f32>) -> f32 {
  let extent = textureDimensions(occluders) - vec2<u32>(0, 1);
  if (extent.y == 0u || index >= 3) { return 1.0; }
  let focal = f32(extent.x) * 0.5 / (view.x * view.z);
  let scale = vec2<f32>(focal, -focal);
  let start = vec2<f32>(extent) * 0.5 + receiver.xy / receiver.z * scale;
  let span = (lamp.xy / lamp.z - receiver.xy / receiver.z) * scale;
  // Reject only on a separating axis of the segment and the padded caster bounds.
  let bounds = textureLoad(occluders, vec2<i32>(extent) - vec2<i32>(1, 0), 0) * vec4<f32>(extent.xyxy);
  let delta = start + 0.5 * (span - bounds.xy - bounds.zw);
  let halfExtent = 0.5 * (bounds.zw - bounds.xy) + 1.0;
  let axis = vec2<f32>(span.y, -span.x);
  if (any(abs(delta) > halfExtent + 0.5 * abs(span)) ||
      abs(dot(delta, axis)) > dot(halfExtent, abs(axis))) { return 1.0; }
  let steps = i32(min(ceil(length(span)), 12.0));
  let pixel = 1.0 / focal;
  let bias = max(pixel, 0.001);
  let thickness = min(0.06, 12.0 * pixel);
  for (var j = 0; j < steps; j++) {
    let t = (f32(j) + 0.75) / f32(steps);
    let q = start + t * span;
    if (any(q < vec2<f32>(0.0)) || any(q >= vec2<f32>(extent))) { break; }
    let b = vec4<u32>(round(textureLoad(occluders, vec2<i32>(q), 0) * 255.0));
    if ((b.a & (1u << u32(index))) == 0u) { continue; }
    let depth = bitcast<f32>((b.r << 8u) | (b.g << 16u) | (b.b << 24u));
    let gap = 1.0 - depth * mix(1.0 / receiver.z, 1.0 / lamp.z, t);
    if (gap <= bias || gap >= thickness) { continue; }
    return 1.0 - smoothstep(bias, bias + 0.75 * pixel, gap) * (1.0 - smoothstep(thickness * 0.75, thickness, gap));
  }
  return 1.0;
}

fn localLighting(input: VertexOut, base: vec4<f32>) -> vec4<f32> {
  let view = forward_lights[0];
  if (input.normal_depth.w <= 0.0) { return base; }
  let n2 = dot(input.normal_depth.xyz, input.normal_depth.xyz);
  if (n2 <= 0.0) { return base; }
  let n = input.normal_depth.xyz * inverseSqrt(n2);
  let xy = (input.clip_pos.xy - view.xy) * vec2<f32>(view.z, -view.z);
  let receiver = vec3<f32>(xy, 1.0) / input.normal_depth.w;
  var diffuse = vec3<f32>(0.0);
  let count = min(i32(view.w), ${WEB_LIGHT_LIMIT});
  for (var i = 0; i < count; i++) {
    let lamp = forward_lights[1 + 2*i];
    let delta = lamp.xyz - receiver;
    let d2 = dot(delta, delta);
    let falloff = 1.0 - d2 / (lamp.w * lamp.w);
    if (falloff <= 0.0) { continue; }
    let cosine = dot(n, delta) * inverseSqrt(max(d2, 1e-12));
    let wrap = clamp(0.75 * cosine + 0.25, 0.0, 1.0);
    if (wrap == 0.0) { continue; }
    let energy = forward_lights[2 + 2*i];
    let visibility = localVisibility(receiver, lamp.xyz, i, view);
    diffuse += energy.rgb * (energy.a * wrap * falloff * falloff * 0.32 * visibility);
  }
  let peak = max(diffuse.r, max(diffuse.g, diffuse.b));
  if (peak <= 0.0) { return base; }
  let srgb = base.rgb;
  var linear = select(pow((srgb + 0.055) / 1.055, vec3<f32>(2.4)), srgb / 12.92, srgb <= vec3<f32>(0.04045));
  linear *= 1.0 + diffuse / max(peak, 1.0);
  let color = select(1.055 * pow(linear, vec3<f32>(1.0/2.4)) - 0.055, 12.92 * linear, linear <= vec3<f32>(0.0031308));
  return vec4<f32>(color, base.a);
}

@fragment
fn fs_main_lit(input: VertexOut) -> @location(0) vec4<f32> {
  return localLighting(input, input.color);
}

@fragment
fn fs_sampled_lit(input: VertexOut) -> @location(0) vec4<f32> {
  return localLighting(input, textureSample(page, page_sampler, input.uv_row.xy) * input.color);
}

@fragment
fn fs_indexed_lit(input: VertexOut) -> @location(0) vec4<f32> {
  return localLighting(input, indexedColor(input));
}
`;

export const DEFAULT_WEBGPU_SCENE_WGSL = `
struct VertexIn {
  @location(0) pos: vec3<f32>,
  @location(1) color: vec4<f32>,
};

struct VertexOut {
  @builtin(position) clip_pos: vec4<f32>,
  @location(0) color: vec4<f32>,
  @location(1) uv_row: vec3<f32>,
  @location(2) normal_depth: vec4<f32>,
};

@vertex
fn vs_main(input: VertexIn) -> VertexOut {
  var out: VertexOut;
  out.clip_pos = vec4<f32>(input.pos, 1.0);
  out.color = input.color;
  out.uv_row = vec3<f32>(0.0);
  return out;
}

@vertex
fn vs_sampled(input: VertexIn, @location(2) uv_row: vec3<f32>) -> VertexOut {
  return VertexOut(vec4<f32>(input.pos, 1.0), input.color, uv_row, vec4<f32>(0.0));
}

@vertex
fn vs_lit(input: VertexIn, @location(2) uv_row: vec3<f32>, @location(3) normal_depth: vec4<f32>) -> VertexOut {
  return VertexOut(vec4<f32>(input.pos, 1.0), input.color, uv_row, normal_depth);
}

@fragment
fn fs_main(input: VertexOut) -> @location(0) vec4<f32> {
  return input.color;
}

@group(0) @binding(0) var page: texture_2d<f32>;
@group(0) @binding(1) var page_sampler: sampler;
@group(0) @binding(2) var palette: texture_2d<f32>;
@group(0) @binding(3) var<uniform> forward_lights: array<vec4<f32>, ${WEB_LIGHT_ROWS}>;

@fragment
fn fs_sampled(input: VertexOut) -> @location(0) vec4<f32> {
  return textureSample(page, page_sampler, input.uv_row.xy) * input.color;
}

fn indexedColor(input: VertexOut) -> vec4<f32> {
  let index = textureSample(page, page_sampler, input.uv_row.xy).r * 255.0;
  let address = vec2<i32>(round(vec2<f32>(index, input.uv_row.z)));
  let size = vec2<i32>(textureDimensions(palette));
  if (any(address < vec2<i32>(0)) || any(address >= size)) { return vec4<f32>(0.0); }
  return textureLoad(palette, address, 0) * input.color;
}

@fragment
fn fs_indexed(input: VertexOut) -> @location(0) vec4<f32> {
  return indexedColor(input);
}

${WEBGPU_MESH_LIGHTING_WGSL}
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
  mode: number,
): WebGpuPipelineLike {
  const attributes = [
    { shaderLocation: 0, offset: 0, format: "float32x3" },
    { shaderLocation: 1, offset: 12, format: "float32x4" },
  ];
  if (mode !== SCENE.color) attributes.push({ shaderLocation: 2, offset: 28, format: "float32x3" });
  const lit = (mode & SCENE.lit) !== 0;
  if (lit) attributes.push({ shaderLocation: 3, offset: 40, format: "float32x4" });
  const stride = lit ? WEB_LIT_FLOATS : mode === SCENE.color ? WEB_VERTEX_FLOATS : WEB_SAMPLED_FLOATS;
  const fragment = ["fs_main", "fs_main", "fs_sampled", "fs_indexed"][mode & ~SCENE.lit];
  return device.createRenderPipeline({
    label: `engine_web_scene_pipeline_${spec.label}`,
    layout: "auto",
    vertex: {
      module: shaderModule,
      entryPoint: lit ? "vs_lit" : mode === SCENE.color ? "vs_main" : "vs_sampled",
      buffers: [{ arrayStride: stride * Float32Array.BYTES_PER_ELEMENT, attributes }],
    },
    fragment: {
      module: shaderModule,
      entryPoint: lit ? fragment + "_lit" : fragment,
      targets: [{ format, blend: { color: spec.color, alpha: spec.alpha } }],
    },
    primitive: { topology: "triangle-list", cullMode: "none" },
  });
}

interface ResidentTexture {
  texture: WebGpuTextureLike;
  view: unknown;
  width: number;
  height: number;
  flags: number;
  hashLow: number;
  hashHigh: number;
}

class WebGpuMaterials {
  readonly #device: WebGpuDeviceLike;
  readonly #shader: WebGpuShaderModuleLike;
  readonly #format: string;
  readonly #textures: ResidentTexture[] = [];
  readonly #samplers = new Map<number, unknown>();
  readonly #pipelines = new Map<number, WebGpuPipelineLike>();
  readonly #bindings = new Map<string, unknown>();
  #lightBuffer?: WebGpuBufferLike;
  #emptyDepth?: WebGpuTextureLike;
  #lit = false;

  constructor(target: WebGpuTarget, shader: WebGpuShaderModuleLike) {
    this.#device = target.device;
    this.#format = target.format;
    this.#shader = shader;
    for (const [index, spec] of BLEND_SPECS.entries()) {
      this.#pipelines.set(index, createBlendPipeline(target.device, shader, target.format, spec, SCENE.color));
    }
  }

  #upload(frame: WebSampledFrame, offset: number): void {
    const words = frame.textures;
    const pointer = words[offset];
    const width = words[offset + 1];
    const height = words[offset + 2];
    const flags = words[offset + 3];
    const hashLow = words[offset + 4];
    const hashHigh = words[offset + 5];
    const indexed = (flags & WEB_TEXTURE_INDEXED) !== 0;
    const bytesPerRow = width * (indexed ? 1 : 4);
    const end = pointer + bytesPerRow * height;
    if (!pointer || !width || !height || end > frame.heap.byteLength) throw new RangeError("Invalid sampled texture");
    const slot = offset / WEB_TEXTURE_WORDS;
    let resident = this.#textures[slot];
    if (!resident || resident.width !== width || resident.height !== height || resident.flags !== flags) {
      resident?.texture.destroy();
      const texture = required(
        this.#device.createTexture?.({
          size: { width, height },
          format: indexed ? "r8unorm" : "rgba8unorm",
          usage: GPU_TEXTURE_BINDING | GPU_TEXTURE_COPY_DST,
        }),
        "no-webgpu-texture",
      );
      resident = { texture, view: texture.createView(), width, height, flags, hashLow: -1, hashHigh: -1 };
      this.#textures[slot] = resident;
      this.#bindings.clear();
    }
    if (resident.hashLow === hashLow && resident.hashHigh === hashHigh) return;
    if (!this.#device.queue.writeTexture) throw new ProbeFallback("no-webgpu-texture-upload");
    this.#device.queue.writeTexture(
      { texture: resident.texture },
      frame.heap.subarray(pointer, end),
      { bytesPerRow },
      { width, height },
    );
    resident.hashLow = hashLow;
    resident.hashHigh = hashHigh;
  }

  sync(frame?: WebSampledFrame): void {
    this.#lit = frame?.lighting !== undefined;
    if (frame?.lighting) {
      this.#lightBuffer ??= this.#device.createBuffer({
        size: WEB_LIGHT_FLOATS * Float32Array.BYTES_PER_ELEMENT,
        usage: GPUBUFFER_USAGE_UNIFORM | GPUBUFFER_USAGE_COPY_DST,
        label: "engine_web_local_lights",
      });
      this.#device.queue.writeBuffer(this.#lightBuffer, 0, frame.lighting);
    }
    const size = frame?.textures.length ?? 0;
    while (this.#textures.length * WEB_TEXTURE_WORDS > size) {
      this.#textures.pop()?.texture.destroy();
      this.#bindings.clear();
    }
    if (!frame) return;
    for (let i = 0; i < size; i += WEB_TEXTURE_WORDS) this.#upload(frame, i);
  }

  #sampler(flags: number): unknown {
    if (!this.#samplers.has(flags)) {
      const address = flags & WEB_TEXTURE_REPEAT ? "repeat" : "clamp-to-edge";
      const filter = flags & WEB_TEXTURE_LINEAR ? "linear" : "nearest";
      this.#samplers.set(
        flags,
        required(
          this.#device.createSampler?.({
            addressModeU: address,
            addressModeV: address,
            magFilter: filter,
            minFilter: filter,
          }),
          "no-webgpu-sampler",
        ),
      );
    }
    return this.#samplers.get(flags);
  }

  #occluders(): unknown {
    const tail = this.#textures.at(-1);
    if (tail && (tail.flags & WEB_TEXTURE_OCCLUDERS)) return tail.view;
    // Older sampled frames have no depth texture. A one-texel binding disables tracing.
    this.#emptyDepth ??= required(
      this.#device.createTexture?.({ size: { width: 1, height: 1 }, format: "rgba8unorm", usage: GPU_TEXTURE_BINDING }),
      "no-webgpu-occlusion-binding",
    );
    return this.#emptyDepth.createView();
  }

  #createBinding(key: number, page: number, palette: number): unknown {
    const entries: Array<{ binding: number; resource: unknown }> = [];
    if (page) {
      const tex = this.#textures[page - 1];
      entries.push({ binding: 0, resource: tex.view }, { binding: 1, resource: this.#sampler(tex.flags) });
    }
    if (palette) entries.push({ binding: 2, resource: this.#textures[palette - 1].view });
    if (this.#lit) entries.push({ binding: 3, resource: { buffer: this.#lightBuffer } }, { binding: 4, resource: this.#occluders() });
    const layout = required(this.#pipelines.get(key)?.getBindGroupLayout?.(0), "no-webgpu-texture-layout");
    return required(this.#device.createBindGroup?.({ layout, entries }), "no-webgpu-texture-binding");
  }

  #bindMaterial(pass: WebGpuRenderPassEncoderLike, key: number, page: number, palette: number): void {
    if (!page && !this.#lit) return;
    if (!pass.setBindGroup) throw new ProbeFallback("no-webgpu-bind-group");
    const id = `${key}:${page}:${palette}`;
    if (!this.#bindings.has(id)) this.#bindings.set(id, this.#createBinding(key, page, palette));
    pass.setBindGroup(0, this.#bindings.get(id));
  }

  #pipelineKey(blend: number, page: number, palette: number, sampled: boolean): number {
    const material = palette ? SCENE.indexed : page ? SCENE.image : sampled ? SCENE.solid : SCENE.color;
    const mode = this.#lit ? material | SCENE.lit : material;
    const index = blend < BLEND_SPECS.length ? blend : 0;
    const key = mode * BLEND_SPECS.length + index;
    if (!this.#pipelines.has(key)) {
      this.#pipelines.set(key, createBlendPipeline(this.#device, this.#shader, this.#format, BLEND_SPECS[index], mode));
    }
    return key;
  }

  draw(pass: WebGpuRenderPassEncoderLike, batches: Uint32Array, sampled: boolean): void {
    const step = sampled ? WEB_DRAW_WORDS : 3;
    let bound = -1;
    for (let i = 0; i + step <= batches.length; i += step) {
      const count = batches[i + 1];
      if (!count) continue;
      const page = sampled ? batches[i + 3] : 0;
      const palette = sampled ? batches[i + 4] : 0;
      const key = this.#pipelineKey(batches[i + 2], page, palette, sampled);
      if (key !== bound) {
        pass.setPipeline(this.#pipelines.get(key));
        bound = key;
      }
      this.#bindMaterial(pass, key, page, palette);
      pass.draw(count, 1, batches[i], 0);
    }
  }

  destroy(): void {
    this.sync();
    this.#lightBuffer?.destroy();
    this.#lightBuffer = undefined;
    this.#emptyDepth?.destroy();
    this.#emptyDepth = undefined;
    this.#bindings.clear();
    this.#pipelines.clear();
    this.#samplers.clear();
  }
}

function createFrameUpload(device: WebGpuDeviceLike) {
  let vertexBuffer: WebGpuBufferLike | null = null;

  const ensureVertexBuffer = (byteLength: number): WebGpuBufferLike => {
    if (vertexBuffer && byteLength <= vertexBuffer.size) return vertexBuffer;
    vertexBuffer?.destroy();
    const alignedBytes = Math.max(4096, Math.ceil(byteLength / 256) * 256);
    vertexBuffer = device.createBuffer({
      size: alignedBytes,
      usage: GPUBUFFER_USAGE_VERTEX | GPUBUFFER_USAGE_COPY_DST,
      label: "engine_web_frame_vb",
    });
    return vertexBuffer;
  };

  const upload = (vertices: Float32Array): WebGpuBufferLike | null => {
    const byteLength = vertices.byteLength;
    if (byteLength <= 0) return null;
    const buffer = ensureVertexBuffer(byteLength);
    const byteView = new Uint8Array(vertices.buffer, vertices.byteOffset, byteLength);
    device.queue.writeBuffer(buffer, 0, byteView, 0, byteLength);
    return buffer;
  };
  return {
    upload,
    destroy() {
      vertexBuffer?.destroy();
      vertexBuffer = null;
    },
  };
}

class FramePresenter implements WebGpuFramePresenter {
  readonly format: string;
  readonly wgslSource: string;
  readonly #target: WebGpuTarget;
  readonly #stream: ReturnType<typeof createFrameUpload>;
  readonly #materials: WebGpuMaterials;

  constructor(target: WebGpuTarget, shader: WebGpuShaderModuleLike, wgslSource: string) {
    this.format = target.format;
    this.wgslSource = wgslSource;
    this.#target = target;
    this.#stream = createFrameUpload(target.device);
    this.#materials = new WebGpuMaterials(target, shader);
  }

  render(
    vertices: Float32Array,
    vertexCount: number,
    clearColor: ClearColor,
    batches?: Uint32Array | WebSampledFrame,
  ): boolean {
    const { device, context } = this.#target;
    const sampled = batches instanceof Uint32Array ? undefined : batches;
    if (sampled?.lighting && sampled.lighting.length !== WEB_LIGHT_FLOATS) return false;
    const floats = vertexCount * (sampled?.lighting ? WEB_LIT_FLOATS : sampled ? WEB_SAMPLED_FLOATS : WEB_VERTEX_FLOATS);
    if (vertices.length < floats) return false;
    const buffer = this.#stream.upload(vertices.subarray(0, floats));
    this.#materials.sync(sampled);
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
      const clip = sampled?.scissor;
      if (clip) pass.setScissorRect(clip[0], clip[1], clip[2], clip[3]);
      pass.setVertexBuffer(0, buffer);
      const draws = batches instanceof Uint32Array ? batches : sampled?.draws;
      this.#materials.draw(pass, draws?.length ? draws : new Uint32Array([0, vertexCount, 0, 0, 0]), !!sampled);
    }
    pass.end();
    device.queue.submit([encoder.finish()]);
    return true;
  }

  destroy(): void {
    this.#materials.destroy();
    this.#stream.destroy();
  }
}

async function buildWebGpuSelection(
  gpu: WebGpuInterfaceLike,
  canvas: WebGpuCanvasLike,
  wgslSource: string,
): Promise<WebGraphicsBackendSelection> {
  try {
    const target = await acquireTarget(gpu, canvas);
    const shaderModule = await compileSceneShader(target.device, wgslSource);
    const presenter = new FramePresenter(target, shaderModule, wgslSource);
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
