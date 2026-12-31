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

export interface EmbedBridgeOptions {
  readonly parent: EmbedTarget;
  readonly origin: string;
  dispatch(json: string): string;
  onAction?(action: string, reply: JsonRecord): void;
}

export interface EmbedBridge {
  receive(event: EmbedEventLike): void;
  announceReady(): void;
  send(message: JsonRecord): JsonRecord;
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

function studioCompletion(request: JsonRecord, reply: JsonRecord): JsonRecord | null {
  if (reply.ok === false) {
    const detail = reply.message ?? reply.error;
    return { type: "bof3:error", message: typeof detail === "string" ? detail : "Embed action failed" };
  }
  if (reply.ok !== true) return null;
  switch (request.type) {
    case "bof3:mount-inputs":
      return { type: "bof3:mounted" };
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

export function createEmbedBridge(options: EmbedBridgeOptions): EmbedBridge {
  const send = (message: JsonRecord): JsonRecord => {
    const type = String(message.type);
    const reply = parseReply(options.dispatch(serializeEmbedMessage(message)), type);
    const completion = type.startsWith("bof3:") ? studioCompletion(message, reply) : null;
    if (reply.type === "bof3:error" && completion) {
      options.parent.postMessage({ ...reply, ...completion }, options.origin);
    } else {
      options.parent.postMessage(reply, options.origin);
      if (completion) options.parent.postMessage(completion, options.origin);
    }
    if (reply.ok !== false) options.onAction?.(embedAction(type), reply);
    return reply;
  };
  return {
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
  options: Pick<EmbedBridgeOptions, "dispatch" | "onAction">,
): EmbedBridge | null {
  if (win.parent === win) return null;
  const origin = resolveStudioOrigin(readOriginEnv(win.document, win.location));
  if (!origin) return null;
  const bridge = createEmbedBridge({ ...options, parent: win.parent, origin });
  const onMessage = (event: MessageEvent): void => bridge.receive(event);
  win.addEventListener("message", onMessage);
  win.addEventListener("pagehide", () => win.removeEventListener("message", onMessage), { once: true });
  bridge.announceReady();
  return bridge;
}
