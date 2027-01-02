// Strict origin-checked postMessage bridge between a parent Studio frame and the WASM embed dispatcher.

export const EMBED_TYPE_PATTERN = /^(bof3|openbof3|embed):[a-z-]+$/;

export interface OriginEnv {
  readonly meta: string;
  readonly query: string;
  readonly referrer: string;
  readonly locationOrigin: string;
}

type JsonRecord = Record<string, unknown>;

function parseUrl(value: string): URL | null {
  try {
    return new URL(value);
  } catch {
    return null;
  }
}

function isExactHttpOrigin(parsed: URL | null, value: string): boolean {
  return parsed !== null && /^https?:$/.test(parsed.protocol) && parsed.origin === value;
}

function exactHttpOrigin(value: string): string | null {
  return isExactHttpOrigin(parseUrl(value), value) ? value : null;
}

// ?studio_origin= is honored only when it is an exact http(s) origin that matches document.referrer.
// Returns null (refuse the bridge) when the query is unparseable, undefined to fall through.
function queryOrigin(query: string, referrer: string): string | null | undefined {
  if (!query) return undefined;
  const parsed = parseUrl(query);
  if (!parsed) return null;
  if (!isExactHttpOrigin(parsed, query)) return undefined;
  const ref = referrer ? parseUrl(referrer)?.origin ?? "" : "";
  return !ref || ref === parsed.origin ? parsed.origin : undefined;
}

// Resolution order: <meta name="studio-origin">, then a referrer-matched ?studio_origin=, then location.origin.
export function resolveStudioOrigin(env: OriginEnv): string | null {
  const meta = env.meta.trim();
  if (meta) return exactHttpOrigin(meta);
  const fromQuery = queryOrigin(env.query.trim(), env.referrer);
  if (fromQuery === null) return null;
  return fromQuery ?? exactHttpOrigin(env.locationOrigin);
}

export function readOriginEnv(doc: Document, loc: Location): OriginEnv {
  const meta = doc.querySelector<HTMLMetaElement>('meta[name="studio-origin"]')?.content ?? "";
  return {
    meta,
    query: new URLSearchParams(loc.search).get("studio_origin") ?? "",
    referrer: doc.referrer,
    locationOrigin: loc.origin,
  };
}

export function isEmbedMode(search: string): boolean {
  return new URLSearchParams(search).get("embed") === "studio";
}

export function isAcceptedEmbedType(type: unknown): type is string {
  return typeof type === "string" && EMBED_TYPE_PATTERN.test(type);
}

function isRecord(value: unknown): value is JsonRecord {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function isBinary(value: unknown): boolean {
  if (value instanceof ArrayBuffer || ArrayBuffer.isView(value)) return true;
  return typeof SharedArrayBuffer !== "undefined" && value instanceof SharedArrayBuffer;
}

function renameField(record: JsonRecord, from: string, to: string): void {
  if (!(from in record)) return;
  if (!(to in record)) record[to] = record[from];
  delete record[from];
}

// Flattens `{...data, ...data.payload}`, maps Studio camelCase IDs to dispatcher fields, drops binary.
export function normalizeEmbedMessage(data: unknown): JsonRecord | null {
  if (!isRecord(data) || !isAcceptedEmbedType(data.type)) return null;
  const payload = isRecord(data.payload) ? data.payload : {};
  const flat: JsonRecord = { ...data, ...payload, type: data.type };
  delete flat.payload;
  renameField(flat, "sliceId", "slice");
  renameField(flat, "stateId", "state_id");
  for (const [key, value] of Object.entries(flat)) {
    if (isBinary(value)) delete flat[key];
  }
  return flat;
}

export function serializeEmbedMessage(message: JsonRecord): string {
  return JSON.stringify(message, (_key, value: unknown) => (isBinary(value) ? undefined : value));
}

export interface EmbedEventLike {
  readonly source: unknown;
  readonly origin: string;
  readonly data: unknown;
}

export function acceptsEmbedEvent(event: EmbedEventLike, parent: unknown, origin: string): boolean {
  return event.source === parent && event.origin === origin;
}

export function embedAction(type: string): string {
  return type.slice(type.indexOf(":") + 1);
}

export interface EmbedTarget {
  postMessage(message: unknown, targetOrigin: string): void;
}

interface DiscPreview {
  worker: Worker;
  canvas: OffscreenCanvas;
  restore(): void;
}

interface LiveSession {
  control(action: string, requestId?: string): void;
  dispose(): void;
}

export interface EmbedBridgeOptions {
  readonly parent: EmbedTarget;
  readonly origin: string;
  readonly runtimeOrigin?: string;
  openDisc?(): DiscPreview;
  openLive?(image: Blob, backend: "webgl2" | "webgpu", report: (state: JsonRecord) => void): LiveSession;
  dispatch(json: string): string;
  onAction?(action: string, reply: JsonRecord): void;
}

export interface EmbedBridge {
  receive(event: EmbedEventLike): void;
  announceReady(): void;
  send(message: JsonRecord): void;
  dispose(): void;
}

function parseReply(text: string, type: string): JsonRecord {
  try {
    const parsed: unknown = JSON.parse(text);
    if (isRecord(parsed)) return parsed;
  } catch {
    // Fall through to the structured error below.
  }
  return { type: `${type.split(":")[0] ?? "embed"}:error`, ok: false, error: "invalid dispatcher reply" };
}

function mountedReply(reply: JsonRecord): JsonRecord {
  const result: JsonRecord = { type: "bof3:mounted" };
  if (reply.discImage) {
    result.discImage = true;
    result.mounted = reply.mounted;
    result.fallback = reply.fallback;
    if (reply.live) result.live = true;
  }
  return result;
}

function studioCompletion(request: JsonRecord, reply: JsonRecord): JsonRecord | null {
  // Preview requests have one correlated response, even on failure.
  if (embedAction(String(request.type)) === "preview") return null;
  if (reply.ok === false) {
    const detail = reply.message ?? reply.error;
    return { type: "bof3:error", message: typeof detail === "string" ? detail : "Embed action failed" };
  }
  if (reply.ok !== true) return null;
  switch (request.type) {
    case "bof3:mount-inputs":
      return mountedReply(reply);
    case "bof3:play-slice":
    case "bof3:load-state": {
      const sliceId = request.slice ?? reply.slice;
      return { type: "bof3:state-loaded", sliceId: typeof sliceId === "string" ? sliceId : undefined };
    }
    case "bof3:unload-state":
      return { type: "bof3:state-unloaded", reason: typeof request.reason === "string" ? request.reason : undefined };
    default:
      return null;
  }
}

function publishReply(options: EmbedBridgeOptions, message: JsonRecord, reply: JsonRecord): void {
  const sameOrigin = options.origin === options.runtimeOrigin;
  const type = String(message.type);
  const action = embedAction(type);
  const preview = action === "preview";
  if (preview) {
    reply = { ...reply, type, requestId: message.requestId };
  } else if (action === "ready") {
    if (!sameOrigin) reply.preview = false;
    if (sameOrigin && options.openDisc) reply.discImage = true;
    if (sameOrigin && options.openDisc && options.openLive && type === "bof3:ready") reply.live = true;
  }
  const completion = type.startsWith("bof3:") ? studioCompletion(message, reply) : null;
  postStudioMessages(options, reply, completion);
  if (reply.ok === false && !(preview && sameOrigin)) return;
  options.onAction?.(action, reply);
}

function postStudioMessages(options: EmbedBridgeOptions, reply: JsonRecord, completion: JsonRecord | null): void {
  if (reply.type === "bof3:error" && completion) {
    options.parent.postMessage({ ...reply, ...completion }, options.origin);
  } else {
    options.parent.postMessage(reply, options.origin);
    if (completion) options.parent.postMessage(completion, options.origin);
  }
}

class DiscChannel {
  private disc?: DiscPreview;
  private live?: LiveSession;
  private pending?: JsonRecord;
  private readonly options: EmbedBridgeOptions;

  constructor(options: EmbedBridgeOptions) {
    this.options = options;
  }

  dispose(): void {
    this.live?.dispose();
    this.live = undefined;
    this.disc?.worker.terminate();
    this.disc?.restore();
    this.disc = undefined;
    this.pending = undefined;
  }

  private finish(worker: Worker, reply: JsonRecord): void {
    if (this.disc?.worker !== worker || !this.pending) return;
    const message = this.pending;
    this.pending = undefined;
    if (reply.ok !== true && embedAction(String(message.type)) === "mount-inputs") this.dispose();
    publishReply(this.options, message, { ...reply, type: message.type, discImage: true });
  }

  private mountLive(message: JsonRecord, image: Blob): void {
    const backend = message.backend ?? "webgl2";
    if (message.type !== "bof3:mount-inputs" || !this.options.openLive || (backend !== "webgl2" && backend !== "webgpu")) {
      return rejectMessage(this.options, message, "Live playback or renderer unavailable");
    }
    this.pending = message;
    const session = this.options.openLive(image, backend, (state) => {
      if (this.live !== session) return;
      if (this.pending) {
        this.pending = undefined;
        if (!state.ok) {
          this.dispose();
          return rejectMessage(this.options, message, String(state.error));
        }
        publishReply(this.options, message, {
          type: message.type, ok: true, live: true, discImage: true, mounted: 1, fallback: false,
        });
      }
      this.sendState(state);
      if (state.terminated) this.dispose();
    });
    this.live = session;
  }

  private sendState(state: JsonRecord): void {
    this.options.parent.postMessage({ type: "bof3:live-state", ...state }, this.options.origin);
  }

  control(message: JsonRecord): void {
    const { action, requestId } = message;
    if (requestId !== undefined && (typeof requestId !== "string" || !requestId.length || requestId.length > 128)) {
      return this.sendState({ ok: false, error: "Invalid request ID" });
    }
    if (!this.live || this.pending) {
      return this.sendState({ ok: false, requestId, error: "No ready live session" });
    }
    this.live.control(typeof action === "string" ? action : "", requestId);
  }

  mount(message: JsonRecord): boolean {
    if (this.pending) {
      publishReply(this.options, this.pending, { type: this.pending.type, ok: false, error: "Disc replaced" });
    }
    this.dispose();
    if (!("discImage" in message) && message.live !== true) return false;
    const { origin, runtimeOrigin, openDisc } = this.options;
    const image = message.discImage;
    if (origin !== runtimeOrigin || !openDisc || !(image instanceof Blob) || !image.size) {
      rejectMessage(this.options, message, "Select a local BIN or ISO data track in a same-origin Studio");
      return true;
    }
    if (message.backend !== undefined && message.backend !== "webgl2" && message.backend !== "webgpu") {
      rejectMessage(this.options, message, "Requested disc renderer unavailable");
      return true;
    }
    try {
      if (message.live === true) {
        this.mountLive(message, image);
        return true;
      }
      this.disc = openDisc();
      const { worker, canvas } = this.disc;
      this.pending = message;
      worker.onmessage = ({ data }) => this.finish(worker, data);
      worker.onerror = () => {
        this.finish(worker, { ok: false, error: "Disc preview worker failed" });
        if (this.disc?.worker === worker) this.dispose();
      };
      worker.postMessage({ image, canvas, backend: message.backend }, [canvas]);
    } catch {
      this.dispose();
      rejectMessage(this.options, message, "Disc preview worker unavailable");
    }
    return true;
  }

  route(message: JsonRecord, action: string, json: string): boolean {
    if (this.live) {
      rejectMessage(this.options, message, "Exit live play before replaying a preview");
      return true;
    }
    if (!this.disc) return false;
    if (this.pending) rejectMessage(this.options, message, "Disc preview is busy");
    else if (action !== "preview" || message.paused === false) {
      rejectMessage(this.options, message, "Disc mode supports paused previews only");
    } else {
      this.pending = message;
      this.disc.worker.postMessage({ json });
    }
    return true;
  }
}

function rejectMessage(options: EmbedBridgeOptions, message: JsonRecord, error: string): void {
  publishReply(options, message, { type: String(message.type), ok: false, error });
}

export function createEmbedBridge(options: EmbedBridgeOptions): EmbedBridge {
  const disc = new DiscChannel(options);
  const send = (message: JsonRecord): void => {
    const type = String(message.type);
    const action = embedAction(type);
    if (type === "bof3:live") return disc.control(message);
    if (action === "preview" && options.origin !== options.runtimeOrigin) {
      return rejectMessage(options, message, "Preview requires a same-origin Studio");
    }
    if (action === "mount-inputs" && disc.mount(message)) return;
    let json: string;
    try {
      json = serializeEmbedMessage(message);
    } catch {
      return rejectMessage(options, message, "Invalid embed message");
    }
    if (action === "preview" && json.length > 131072) return rejectMessage(options, message, "Preview request too large");
    if (!disc.route(message, action, json)) publishReply(options, message, parseReply(options.dispatch(json), type));
  };
  return {
    dispose: () => disc.dispose(),
    receive(event: EmbedEventLike): void {
      if (!acceptsEmbedEvent(event, options.parent, options.origin)) return;
      const message = normalizeEmbedMessage(event.data);
      if (message) send(message);
    },
    announceReady(): void {
      send({ type: "bof3:ready" });
      send({ type: "openbof3:ready" });
    },
    send,
  };
}

// Installs the bridge only when framed by a resolvable http(s) Studio origin; posts the ready handshake.
export function installEmbedBridge(
  win: Window,
  options: Pick<EmbedBridgeOptions, "dispatch" | "onAction" | "openDisc" | "openLive">,
): EmbedBridge | null {
  if (win.parent === win) return null;
  const origin = resolveStudioOrigin(readOriginEnv(win.document, win.location));
  if (!origin) return null;
  const bridge = createEmbedBridge({ ...options, parent: win.parent, origin, runtimeOrigin: win.location.origin });
  const onMessage = (event: MessageEvent): void => bridge.receive(event);
  win.addEventListener("message", onMessage);
  win.addEventListener("pagehide", () => {
    win.removeEventListener("message", onMessage);
    bridge.dispose();
  }, { once: true });
  bridge.announceReady();
  return bridge;
}
