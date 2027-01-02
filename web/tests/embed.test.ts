import assert from "node:assert/strict";
import test from "node:test";
import {
  acceptsEmbedEvent,
  createEmbedBridge,
  type EmbedBridgeOptions,
  isAcceptedEmbedType,
  isEmbedMode,
  normalizeEmbedMessage,
  resolveStudioOrigin,
  serializeEmbedMessage,
} from "../embed.ts";
import {
  KeyboardInput,
  dpadMaskFromVector,
  gamepadMask,
  INPUT_BITS,
  keyCodeMask,
  normalizeTurbo,
  pollGamepadMask,
  playerShortcut,
} from "../input.ts";
import { TouchInput } from "../touch_pad.ts";
import {
  probeWebGpuBackend,
  type WebGpuCanvasLike,
  type WebGpuInterfaceLike,
} from "../webgpu_presenter.ts";

test("resolveStudioOrigin enforces meta, referrer-matched query, and http(s)-only fallback", () => {
  assert.equal(
    resolveStudioOrigin({
      meta: "https://studio.example",
      query: "https://ignored.example",
      referrer: "",
      locationOrigin: "https://self.example",
    }),
    "https://studio.example",
  );
  assert.equal(
    resolveStudioOrigin({
      meta: "javascript:alert(1)",
      query: "",
      referrer: "",
      locationOrigin: "https://self.example",
    }),
    null,
  );
  assert.equal(
    resolveStudioOrigin({
      meta: "",
      query: "https://studio.example",
      referrer: "https://studio.example/editor/1",
      locationOrigin: "https://self.example",
    }),
    "https://studio.example",
  );
  assert.equal(
    resolveStudioOrigin({
      meta: "",
      query: "https://evil.example",
      referrer: "https://studio.example/editor/1",
      locationOrigin: "https://self.example",
    }),
    "https://self.example",
  );
  assert.equal(
    resolveStudioOrigin({
      meta: "",
      query: "not a url",
      referrer: "",
      locationOrigin: "https://self.example",
    }),
    null,
  );
  assert.equal(
    resolveStudioOrigin({
      meta: "",
      query: "",
      referrer: "",
      locationOrigin: "file://",
    }),
    null,
  );
});

test("embed type filter and payload normalization flatten fields and drop binary values", () => {
  assert.equal(isEmbedMode("?embed=studio"), true);
  assert.equal(isEmbedMode("?embed=other"), false);
  assert.equal(isAcceptedEmbedType("bof3:play-slice"), true);
  assert.equal(isAcceptedEmbedType("openbof3:dev-command"), true);
  assert.equal(isAcceptedEmbedType("embed:apply-settings"), true);
  assert.equal(isAcceptedEmbedType("other:play-slice"), false);
  assert.equal(isAcceptedEmbedType("bof3:BadCase"), false);
  assert.equal(isAcceptedEmbedType("bof3:../escape"), false);
  assert.equal(normalizeEmbedMessage({ type: "bad:type" }), null);

  const normalized = normalizeEmbedMessage({
    type: "bof3:load-state",
    extra: 7,
    rawBuf: new ArrayBuffer(8),
    payload: {
      sliceId: "area_024",
      stateId: "snap_01",
      bytes: new Uint8Array([1, 2, 3]),
      nested: { keep: true, bin: new Float32Array([1.5]) },
    },
  });
  assert.ok(normalized);
  assert.equal(normalized.type, "bof3:load-state");
  assert.equal(normalized.extra, 7);
  assert.equal(normalized.slice, "area_024");
  assert.equal(normalized.state_id, "snap_01");
  assert.equal("sliceId" in normalized, false);
  assert.equal("stateId" in normalized, false);
  assert.equal("payload" in normalized, false);
  assert.equal("rawBuf" in normalized, false);
  assert.equal("bytes" in normalized, false);

  const wire = JSON.parse(serializeEmbedMessage(normalized)) as { nested: Record<string, unknown> };
  assert.deepEqual(wire.nested, { keep: true });
});

test("createEmbedBridge checks source and origin, posts ready handshake, and notifies actions", () => {
  const posted: Array<{ message: unknown; origin: string }> = [];
  const actions: string[] = [];
  const parent = {
    postMessage(message: unknown, origin: string) {
      posted.push({ message, origin });
    },
  };
  const bridge = createEmbedBridge({
    parent,
    origin: "https://studio.example",
    dispatch(json) {
      const msg = JSON.parse(json) as { type: string; slice?: string };
      return JSON.stringify({ type: msg.type, ok: true, echo: msg.slice ?? null });
    },
    onAction(action) {
      actions.push(action);
    },
  });

  bridge.announceReady();
  assert.equal(posted.length, 2);
  assert.deepEqual(
    posted.map((p) => (p.message as { type: string }).type),
    ["bof3:ready", "openbof3:ready"],
  );

  // Reject wrong origin or wrong source.
  assert.equal(acceptsEmbedEvent({ source: parent, origin: "https://evil.example", data: {} }, parent, "https://studio.example"), false);
  bridge.receive({ source: {}, origin: "https://studio.example", data: { type: "bof3:play-slice" } });
  bridge.receive({ source: parent, origin: "https://evil.example", data: { type: "bof3:play-slice" } });
  assert.equal(posted.length, 2);

  // Accept valid message and normalize sliceId -> slice.
  bridge.receive({
    source: parent,
    origin: "https://studio.example",
    data: { type: "openbof3:play-slice", payload: { sliceId: "battle_01" } },
  });
  assert.equal(posted.length, 3);
  assert.deepEqual(posted[2], {
    origin: "https://studio.example",
    message: { type: "openbof3:play-slice", ok: true, echo: "battle_01" },
  });
  assert.deepEqual(actions, ["ready", "ready", "play-slice"]);
});

test("Studio receives the dispatcher reply followed by the matching completion at the trusted origin", () => {
  const origin = "https://studio.example";
  const posted: unknown[] = [];
  const parent = {
    postMessage: (message: unknown, target: string) => {
      assert.equal(target, origin);
      posted.push(message);
    },
  };
  const cases = [
    [{ type: "bof3:mount-inputs" }, { type: "bof3:mounted" }],
    [{ type: "bof3:play-slice", payload: { sliceId: "battle" } }, { type: "bof3:state-loaded", sliceId: "battle" }],
    [{ type: "bof3:load-state", payload: { sliceId: "camp" } }, { type: "bof3:state-loaded", sliceId: "camp" }],
    [{ type: "bof3:unload-state", reason: "switch" }, { type: "bof3:state-unloaded", reason: "switch" }],
  ] as const;
  for (const [data, completion] of cases) {
    const reply = { type: data.type, ok: true };
    const studio = createEmbedBridge({ parent, origin, dispatch: () => JSON.stringify(reply) });
    studio.receive({ source: parent, origin, data });
    assert.deepEqual(posted.splice(0), [reply, completion]);
  }

  const failure = { type: "bof3:mount-inputs", ok: false, error: "Mount failed" };
  const failed = createEmbedBridge({ parent, origin, dispatch: () => JSON.stringify(failure) });
  failed.receive({ source: parent, origin, data: { type: failure.type } });
  assert.deepEqual(posted.splice(0), [failure, { type: "bof3:error", message: failure.error }]);

  const invalid = createEmbedBridge({ parent, origin, dispatch: () => "invalid" });
  invalid.receive({ source: parent, origin, data: { type: "bof3:load-state" } });
  assert.deepEqual(posted, [
    { type: "bof3:error", ok: false, error: "invalid dispatcher reply", message: "invalid dispatcher reply" },
  ]);
});

test("Studio previews require the same origin and send one correlated result", () => {
  const origin = "https://studio.example";
  const replies: unknown[] = [];
  const parent = { postMessage: (message: unknown) => replies.push(message) };
  const payload = {
    requestId: "selection-2", steps: [{ ticks: 15 }, { command: "status" }], preset: "vanilla", aspect: "4:3",
  };
  const type = "bof3:preview";
  const event = { source: parent, origin, data: { type, payload } };
  let calls = 0;
  const previewReply = (json: string): string => {
    ++calls;
    assert.deepEqual(JSON.parse(json), { type, ...payload });
    return JSON.stringify({ type, ok: true, ticks: 15 });
  };
  createEmbedBridge({ parent, origin, runtimeOrigin: "https://runtime.example", dispatch: previewReply }).receive(event);
  assert.equal(calls, 0);
  assert.deepEqual(replies.splice(0), [
    { type, requestId: payload.requestId, ok: false, error: "Preview requires a same-origin Studio" },
  ]);
  const bridge = createEmbedBridge({ parent, origin, runtimeOrigin: origin, dispatch: previewReply });
  bridge.receive({ ...event, source: {} });
  bridge.receive({ ...event, origin: "https://elsewhere.example" });
  bridge.receive(event);
  assert.equal(calls, 1);
  assert.deepEqual(replies, [{ type, requestId: payload.requestId, ok: true, ticks: 15 }]);
});

test("Only a same-origin Studio can opt into a live track and control its current worker", () => {
  const origin = "https://studio.example";
  const replies: Record<string, unknown>[] = [];
  const parent = { postMessage: (message: Record<string, unknown>) => replies.push(message) };
  const mount = { type: "bof3:mount-inputs", discImage: new Blob(["track"]), live: true };
  const play = { type: "bof3:live", action: "play", requestId: "start" };
  const sessions: Array<(state: Record<string, unknown>) => void> = [];
  let closed = 0;
  const options: EmbedBridgeOptions = {
    parent, origin, runtimeOrigin: origin,
    dispatch: (json) => JSON.stringify({ type: JSON.parse(json).type, ok: true }),
    openDisc: () => assert.fail("Live playback must have its own session"),
    openLive(image, backend, report) {
      assert.equal(image, mount.discImage);
      assert.equal(backend, "webgl2");
      sessions.push(report);
      return {
        control: (action, requestId) => report({ ok: true, requestId, running: action === "play" }),
        dispose: () => { closed++; },
      };
    },
  };
  const remote = createEmbedBridge({ ...options, runtimeOrigin: "https://runtime.example" });
  remote.send({ type: "bof3:ready" });
  assert.equal(replies.at(-1)?.live, undefined);
  remote.send(mount);
  assert.equal(replies.at(-1)?.type, "bof3:error");
  const bridge = createEmbedBridge(options);
  bridge.send({ type: "bof3:ready" });
  assert.equal(replies.at(-1)?.live, true);
  bridge.receive({ source: {}, origin, data: mount });
  bridge.send({ ...mount, backend: "other" });
  assert.equal(sessions.length, 0);
  bridge.receive({ source: parent, origin, data: mount });
  bridge.send(play);
  assert.equal(replies.at(-1)?.ok, false);
  sessions[0]!({ ok: true, running: false });
  assert.equal(replies.at(-2)?.type, "bof3:mounted");
  assert.equal(replies.at(-2)?.live, true);
  bridge.send({ ...play, requestId: "x".repeat(129) });
  assert.equal(replies.at(-1)?.ok, false);
  bridge.send(play);
  assert.deepEqual(replies.at(-1), { type: "bof3:live-state", ok: true, requestId: "start", running: true });
  bridge.send({ type: "bof3:preview", steps: [{ ticks: 1 }] });
  assert.equal(replies.at(-1)?.ok, false);
  bridge.send(mount);
  const count = replies.length;
  sessions[0]!({ ok: true, running: true });
  assert.equal(replies.length, count);
  sessions[1]!({ ok: true, running: false });
  sessions[1]!({ ok: false, terminated: true });
  assert.equal(replies.at(-1)?.terminated, true);
  bridge.send(play);
  assert.equal(replies.at(-1)?.ok, false);
  assert.equal(closed, 2);
});

test("Local disc previews reject concurrent requests and ignore retired workers", () => {
  const origin = "https://studio.example";
  const replies: Record<string, unknown>[] = [];
  const parent = { postMessage: (message: Record<string, unknown>) => replies.push(message) };
  const sent: unknown[] = [];
  let closed = false;
  const worker = {
    postMessage: (message: unknown) => sent.push(message),
    terminate: () => { closed = true; },
  } as unknown as Worker;
  const bridge = createEmbedBridge({
    parent, origin, runtimeOrigin: origin,
    openDisc: () => ({ worker, canvas: {} as OffscreenCanvas, restore() {} }),
    dispatch: () => JSON.stringify({ type: "bof3:mount-inputs", ok: true, fallback: true }),
  });
  const mount = { type: "bof3:mount-inputs", discImage: new Blob(["track"]), backend: "webgpu" };
  bridge.receive({ source: {}, origin, data: mount });
  bridge.send({ ...mount, backend: "vulkan" });
  assert.deepEqual(replies.at(-1), { type: "bof3:error", message: "Requested disc renderer unavailable" });
  assert.equal(sent.length, 0);
  bridge.receive({ source: parent, origin, data: mount });
  assert.equal(sent.length, 1);
  assert.equal((sent[0] as { backend: string }).backend, "webgpu");
  const finish = (data: unknown) => worker.onmessage?.(new MessageEvent("message", { data }));
  finish({ ok: true, mounted: 1, fallback: false });
  assert.deepEqual(replies.at(-1), { type: "bof3:mounted", discImage: true, mounted: 1, fallback: false });
  const script = { type: "bof3:preview", requestId: "first", steps: [{ ticks: 10 }] };
  bridge.send({ ...script, requestId: "live", paused: false, live: true });
  assert.equal(replies.at(-1)?.error, "Disc mode supports paused previews only");
  assert.equal(sent.length, 1);
  bridge.send(script);
  bridge.send({ ...script, requestId: "second" });
  assert.equal(sent.length, 2);
  assert.equal(replies.at(-1)?.requestId, "second");
  assert.equal(replies.at(-1)?.ok, false);
  bridge.send({ type: "bof3:mount-inputs", disc: { kind: "none" } });
  assert.equal(closed, true);
  const count = replies.length;
  finish({ ok: true });
  assert.equal(replies.length, count);
  assert.equal(replies.filter((reply) => reply.requestId === "first" && reply.ok === false).length, 1);
});

test("dpadMaskFromVector maps deadzone, cardinals, and all four diagonals", () => {
  assert.equal(dpadMaskFromVector(2, 2, 10), 0);
  assert.equal(dpadMaskFromVector(25, 0, 5), INPUT_BITS.right);
  assert.equal(dpadMaskFromVector(-25, 0, 5), INPUT_BITS.left);
  assert.equal(dpadMaskFromVector(0, -25, 5), INPUT_BITS.up);
  assert.equal(dpadMaskFromVector(0, 25, 5), INPUT_BITS.down);
  assert.equal(dpadMaskFromVector(20, -20, 5), INPUT_BITS.up | INPUT_BITS.right);
  assert.equal(dpadMaskFromVector(-20, -20, 5), INPUT_BITS.up | INPUT_BITS.left);
  assert.equal(dpadMaskFromVector(20, 20, 5), INPUT_BITS.down | INPUT_BITS.right);
  assert.equal(dpadMaskFromVector(-20, 20, 5), INPUT_BITS.down | INPUT_BITS.left);
});

test("worker input holds a short tap for one frame and drops pending input on blur or pause", () => {
  const keys = new EventTarget();
  const keyboard = new KeyboardInput(keys as Window, () => false);
  for (const code of ["Enter", "Space"]) keys.dispatchEvent(Object.assign(new Event("keydown"), { code }));
  keys.dispatchEvent(Object.assign(new Event("keyup"), { code: "Enter" }));
  assert.equal(keyboard.mask(), INPUT_BITS.confirm);
  keys.dispatchEvent(Object.assign(new Event("keyup"), { code: "Space" }));
  assert.equal(keyboard.consume(), INPUT_BITS.confirm);
  keys.dispatchEvent(Object.assign(new Event("keydown"), { code: "Enter", altKey: true }));
  assert.equal(keyboard.consume(), 0);
  const tap = () => {
    keys.dispatchEvent(Object.assign(new Event("keydown"), { code: "KeyZ" }));
    keys.dispatchEvent(Object.assign(new Event("keyup"), { code: "KeyZ" }));
  };
  tap();
  assert.equal(keyboard.mask(), 0);
  assert.equal(keyboard.consume(), INPUT_BITS.confirm);
  assert.equal(keyboard.consume(), 0);
  tap();
  keys.dispatchEvent(new Event("blur"));
  assert.equal(keyboard.consume(), 0);
  tap();
  keyboard.releaseAll();
  assert.equal(keyboard.consume(), 0);
});

test("touch input keeps quick taps for one worker frame and releases each contact independently", () => {
  const pad = new TouchInput();
  const { right, up, left, confirm, previous, menu } = INPUT_BITS;
  pad.press(1, right);
  pad.press(1, right | up);
  pad.press(2, confirm);
  pad.press(3, previous);
  pad.release(2, false);
  assert.equal(pad.consume(), right | up | confirm | previous);
  pad.press(1, left);
  assert.equal(pad.consume(), left | previous);
  pad.press(1, left);
  pad.release(1, false);
  assert.equal(pad.consume(), previous);
  pad.press(4, menu);
  pad.release(4, true);
  assert.equal(pad.consume(), previous);
  pad.press(5, confirm);
  pad.release(5, false);
  pad.clear();
  assert.equal(pad.consume(), 0);
});

test("normalizeTurbo, keyCodeMask, and gamepadMask match engine ABI bits", () => {
  assert.equal(normalizeTurbo(1), 1);
  assert.equal(normalizeTurbo("2"), 2);
  assert.equal(normalizeTurbo(4), 4);
  assert.equal(normalizeTurbo(8), 1);
  assert.equal(normalizeTurbo("bad"), 1);

  assert.equal(keyCodeMask("ArrowUp"), INPUT_BITS.up);
  assert.equal(keyCodeMask("ArrowDown"), INPUT_BITS.down);
  assert.equal(keyCodeMask("ArrowLeft"), INPUT_BITS.left);
  assert.equal(keyCodeMask("ArrowRight"), INPUT_BITS.right);
  assert.equal(keyCodeMask("KeyZ"), INPUT_BITS.confirm);
  assert.equal(keyCodeMask("KeyX"), INPUT_BITS.cancel);
  assert.equal(keyCodeMask("KeyA"), INPUT_BITS.left);
  assert.equal(keyCodeMask("KeyS"), INPUT_BITS.down);
  assert.equal(keyCodeMask("KeyQ"), INPUT_BITS.previous);
  assert.equal(keyCodeMask("KeyW"), INPUT_BITS.up);
  assert.equal(keyCodeMask("KeyD"), INPUT_BITS.right);
  assert.equal(keyCodeMask("KeyA", "classic"), INPUT_BITS.partyMenu);
  assert.equal(keyCodeMask("KeyS", "classic"), INPUT_BITS.action);
  assert.equal(keyCodeMask("KeyW", "classic"), INPUT_BITS.next);
  assert.equal(keyCodeMask("KeyP", "classic"), INPUT_BITS.menu);
  assert.equal(keyCodeMask("Digit1"), INPUT_BITS.l2);
  assert.equal(keyCodeMask("Digit2"), INPUT_BITS.r2);
  assert.equal(keyCodeMask("Digit3"), INPUT_BITS.l3);
  assert.equal(keyCodeMask("Digit4"), INPUT_BITS.r3);
  for (const preset of ["modern", "classic"] as const) {
    const keyboard = new KeyboardInput(new EventTarget() as Window, () => false);
    keyboard.setPreset(preset);
    const codes = keyboard.bindings.flatMap((row) => row.codes);
    assert.equal(new Set(codes).size, codes.length);
    assert.equal(keyCodeMask("Enter", preset), INPUT_BITS.confirm);
    assert.equal(keyCodeMask("Space", preset), INPUT_BITS.confirm);
    assert.equal(keyCodeMask("ShiftLeft", preset), INPUT_BITS.dash);
    assert.equal(keyCodeMask("Backspace", preset), INPUT_BITS.cancel);
    assert.equal(keyCodeMask("Escape", preset), 0);
    assert.equal(keyCodeMask("F12", preset), 0);
  }

  const buttons = Array.from({ length: 16 }, () => ({ pressed: false }));
  buttons[0] = { pressed: true }; // A / Confirm
  buttons[3] = { pressed: true }; // Y / AuxNorth
  buttons[5] = { pressed: true }; // R1 / Next
  buttons[8] = { pressed: true }; // Select
  buttons[9] = { pressed: true }; // Start / Menu
  buttons[10] = { pressed: true }; // L3
  buttons[11] = { pressed: true }; // R3
  const mask = gamepadMask({ buttons, axes: [-0.8, 0.7, -0.9, 0.1] });
  assert.equal(
    mask,
    INPUT_BITS.left |
      INPUT_BITS.down |
      INPUT_BITS.confirm |
      INPUT_BITS.auxNorth |
      INPUT_BITS.lookLeft |
      INPUT_BITS.next |
      INPUT_BITS.select |
      INPUT_BITS.menu |
      INPUT_BITS.l3 |
      INPUT_BITS.r3,
  );
  const orbitRight = gamepadMask({ buttons: [], axes: [0, 0, 0.85, 0.1] });
  assert.equal(orbitRight, INPUT_BITS.lookRight);
  const orbitLeft = gamepadMask({ buttons: [], axes: [0, 0, -0.85, -0.1] });
  assert.equal(orbitLeft, INPUT_BITS.lookLeft);
  assert.equal(pollGamepadMask([{ buttons: [{ pressed: true }], axes: [] }], true), INPUT_BITS.cancel);
  assert.equal(pollGamepadMask([{ buttons: [{ pressed: false }, { pressed: true }], axes: [] }], true), INPUT_BITS.confirm);
  assert.equal(gamepadMask({ buttons: [], axes: [0, 0, 0.2, 0.9] }), 0);
  assert.equal(
    pollGamepadMask([null, { buttons, axes: [0, 0] }]),
    mask & ~(INPUT_BITS.left | INPUT_BITS.down | INPUT_BITS.lookLeft),
  );
});

test("WebGPU presenter creates 4 ABR blend pipelines and draws per-batch", async () => {
  const createdPipelines: Array<{ label: string }> = [];
  const drawCalls: Array<{ pipeline: string; count: number; first: number }> = [];
  let currentPipeline = "";

  const mockGpu: WebGpuInterfaceLike = {
    getPreferredCanvasFormat: () => "bgra8unorm",
    async requestAdapter() {
      return {
        async requestDevice() {
          return {
            queue: { writeBuffer() {}, submit() {} },
            createShaderModule() {
              return { async getCompilationInfo() { return { messages: [] }; } };
            },
            createRenderPipeline(desc) {
              const entry = { label: (desc as { label: string }).label };
              createdPipelines.push(entry);
              return entry;
            },
            createBuffer(desc) {
              return { size: desc.size, destroy() {} };
            },
            createCommandEncoder() {
              return {
                beginRenderPass() {
                  return {
                    setPipeline(p) {
                      currentPipeline = (p as { label: string }).label;
                    },
                    setVertexBuffer() {},
                    setScissorRect() {},
                    draw(vertexCount, _inst, firstVertex) {
                      drawCalls.push({ pipeline: currentPipeline, count: vertexCount, first: firstVertex ?? 0 });
                    },
                    end() {},
                  };
                },
                finish() {
                  return {};
                },
              };
            },
          };
        },
      };
    },
  };
  const mockCanvas: WebGpuCanvasLike = {
    getContext: () => ({ configure() {}, getCurrentTexture: () => ({ createView: () => ({}) }) }),
  };

  const selected = await probeWebGpuBackend({ preferredRenderer: "webgpu", gpu: mockGpu, canvas: mockCanvas });
  assert.ok(selected.presenter);
  assert.equal(createdPipelines.length, 4);
  assert.deepEqual(
    createdPipelines.map((p) => p.label),
    [
      "engine_web_scene_pipeline_alpha",
      "engine_web_scene_pipeline_additive",
      "engine_web_scene_pipeline_subtractive",
      "engine_web_scene_pipeline_quarter_additive",
    ],
  );

  const verts = new Float32Array(7 * 12);
  const batches = new Uint32Array([0, 3, 0, 3, 6, 1, 9, 3, 2]);
  selected.presenter.render(verts, 12, [0, 0, 0, 1], batches);
  assert.deepEqual(drawCalls, [
    { pipeline: "engine_web_scene_pipeline_alpha", count: 3, first: 0 },
    { pipeline: "engine_web_scene_pipeline_additive", count: 6, first: 3 },
    { pipeline: "engine_web_scene_pipeline_subtractive", count: 3, first: 9 },
  ]);
  selected.presenter.destroy();
});

test("gamepadMask aligns analog stick deadzones and L2/R2 trigger thresholds with native platform", () => {
  assert.equal(gamepadMask({ buttons: [], axes: [0.3, 0, 0, 0] }), INPUT_BITS.right);
  assert.equal(gamepadMask({ buttons: [], axes: [0.45, 0.45, 0, 0] }), INPUT_BITS.down | INPUT_BITS.right);
  assert.equal(gamepadMask({ buttons: [], axes: [0, 0, 0.4, 0] }), INPUT_BITS.lookRight);
  assert.equal(gamepadMask({ buttons: [], axes: [0, 0, -0.4, 0] }), INPUT_BITS.lookLeft);

  const chord = (...keys: number[]) => ({
    axes: [], buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: keys.includes(i) })),
  });
  assert.equal(playerShortcut([null, chord(8, 3)], false), "guide");
  assert.equal(playerShortcut([chord(8, 9)], false), "controls");
  assert.equal(playerShortcut([chord(10, 11)], true), "menu");
  assert.equal(playerShortcut([chord(8, 3)], true), undefined);
  assert.equal(playerShortcut([chord(8), chord(3)], false), undefined);

  const mkBtns = (v6: number, v7: number) =>
    Array.from({ length: 8 }, (_, i) => ({
      pressed: false,
      value: i === 6 ? v6 : i === 7 ? v7 : 0,
    }));
  assert.equal(gamepadMask({ buttons: mkBtns(0.24, 0.24), axes: [] }), 0);
  assert.equal(gamepadMask({ buttons: mkBtns(0.25, 0.25), axes: [] }), 0);
  assert.equal(gamepadMask({ buttons: mkBtns(0.26, 0), axes: [] }), INPUT_BITS.l2);
  assert.equal(gamepadMask({ buttons: mkBtns(0, 0.26), axes: [] }), INPUT_BITS.r2);
});
