// Engine input mask ABI, keyboard map, Gamepad API polling, and pure d-pad and turbo helpers.

// Bit positions match the engine input ABI consumed by _host_web_push_input.
export const INPUT_BITS = {
  up: 1 << 0,
  down: 1 << 1,
  left: 1 << 2,
  right: 1 << 3,
  confirm: 1 << 4,
  cancel: 1 << 5,
  menu: 1 << 6,
  dash: 1 << 7,
  auxNorth: 1 << 8,
  next: 1 << 13,
  previous: 1 << 14,
  partyMenu: 1 << 16,
  auxWest: 1 << 17,
  action: 1 << 18,
  leader: 1 << 19,
  l2: 1 << 20,
  r2: 1 << 21,
  select: 1 << 22,
  l3: 1 << 23,
  r3: 1 << 24,
  // InputSnapshot decodes these into look_x and strips them from button edges.
  lookLeft: 1 << 25,
  lookRight: 1 << 26,
} as const;

export type InputName = keyof typeof INPUT_BITS;

export interface KeyBinding {
  readonly input: InputName;
  readonly label: string;
  readonly codes: readonly string[];
  readonly keys: string;
}

export type KeyPreset = "modern" | "classic";

const KEY_CAPS: Readonly<Record<string, string>> = {
  NumpadEnter: "Num Enter", ShiftLeft: "L Shift", ShiftRight: "R Shift",
  BracketLeft: "[", BracketRight: "]", Backslash: "\\",
};

function keyboard(preset: KeyPreset) {
  const classic = preset === "classic";
  const directions = (arrow: string, key: string) => classic ? [arrow] : [key, arrow];
  const bind = (input: InputName, label: string, ...codes: string[]): KeyBinding => ({
    input,
    label,
    codes,
    keys: codes.map((code) => KEY_CAPS[code] ?? code.replace(/^(Key|Digit|Arrow)/, "")).join(" / "),
  });
  const bindings = [
    bind("up", "Up", ...directions("ArrowUp", "KeyW")),
    bind("down", "Down", ...directions("ArrowDown", "KeyS")),
    bind("left", "Left", ...directions("ArrowLeft", "KeyA")),
    bind("right", "Right", ...directions("ArrowRight", "KeyD")),
    bind("confirm", "Confirm", "Enter", "Space", "KeyZ"),
    bind("cancel", "Cancel", "Backspace", "KeyX"),
    bind("dash", "Dash", "ShiftLeft", "ShiftRight"),
    bind("partyMenu", "Camp", "KeyI", "KeyC", ...(classic ? ["KeyA"] : [])),
    bind("action", "Field action", "KeyF", "KeyV", ...(classic ? ["KeyS"] : [])),
    bind("previous", "Leader / Previous", "KeyQ", "PageUp"),
    bind("next", "Camera / Next", classic ? "KeyW" : "KeyE", "PageDown"),
    bind("leader", "Switch leader", "KeyL"),
    bind("l2", "L2", "Digit1", "BracketLeft"),
    bind("r2", "R2", "Digit2", "BracketRight"),
    bind("l3", "L3", "Digit3"),
    bind("r3", "R3", "Digit4", "End"),
    bind("menu", "Start", "KeyT", "NumpadEnter", ...(classic ? ["KeyP"] : [])),
    bind("select", "Select", "KeyM", "Backslash"),
  ];
  const byCode = new Map(bindings.flatMap(({ codes, input }) => codes.map((code) => [code, INPUT_BITS[input]] as const)));
  return { bindings, byCode };
}

const keyboards = { modern: keyboard("modern"), classic: keyboard("classic") };

export function keyCodeMask(code: string, preset: KeyPreset = "modern"): number {
  return keyboards[preset].byCode.get(code) ?? 0;
}

// W3C "standard" Gamepad mapping button index -> engine input.
const GAMEPAD_BUTTONS: readonly (InputName | null)[] = [
  "confirm",
  "cancel",
  "auxWest",
  "auxNorth",
  "previous",
  "next",
  "l2",
  "r2",
  "select",
  "menu",
  "l3",
  "r3",
  "up",
  "down",
  "left",
  "right",
];

export interface GamepadLike {
  readonly buttons: ReadonlyArray<{ readonly pressed: boolean; readonly value?: number }>;
  readonly axes: readonly number[];
}

const LEFT_STICK_DEADZONE = 0.25;
const LEFT_STICK_AXIS_RATIO = 0.35;
const RIGHT_STICK_DEADZONE = 0.35;
const TRIGGER_DEADZONE = 0.25;

function stickMask(axes: readonly number[]): number {
  const lx = axes[0] ?? 0;
  const ly = axes[1] ?? 0;
  const rx = axes[2] ?? 0;
  const ry = axes[3] ?? 0;
  let mask = 0;
  const len = Math.hypot(lx, ly);
  if (len >= LEFT_STICK_DEADZONE) {
    const axisThreshold = LEFT_STICK_AXIS_RATIO * len;
    if (Math.abs(ly) >= axisThreshold) mask |= ly < 0 ? INPUT_BITS.up : INPUT_BITS.down;
    if (Math.abs(lx) >= axisThreshold) mask |= lx < 0 ? INPUT_BITS.left : INPUT_BITS.right;
  }
  if (Math.abs(rx) >= RIGHT_STICK_DEADZONE && Math.abs(rx) >= Math.abs(ry)) {
    mask |= rx < 0 ? INPUT_BITS.lookLeft : INPUT_BITS.lookRight;
  }
  return mask;
}

export function playerShortcut(pads: Iterable<GamepadLike | null>, embedded: boolean) {
  for (const pad of pads) {
    if (!pad) continue;
    const buttons = pad.buttons;
    if (buttons[16]?.pressed || (buttons[10]?.pressed && buttons[11]?.pressed)) return "menu";
    if (embedded || !buttons[8]?.pressed) continue;
    if (buttons[9]?.pressed) return "controls";
    if (buttons[3]?.pressed) return "guide";
  }
  return undefined;
}

export function gamepadMask(pad: GamepadLike): number {
  let mask = stickMask(pad.axes);
  GAMEPAD_BUTTONS.forEach((input, index) => {
    if (!input) return;
    const btn = pad.buttons[index];
    const isTrigger = index === 6 || index === 7;
    const active =
      Boolean(btn?.pressed) ||
      (isTrigger && typeof btn?.value === "number" && btn.value > TRIGGER_DEADZONE);
    if (active) mask |= INPUT_BITS[input];
  });
  return mask;
}

export function pollGamepadMask(pads: Iterable<GamepadLike | null>, swap = false): number {
  let mask = 0;
  for (const pad of pads) {
    if (pad) mask |= gamepadMask(pad);
  }
  const pair = INPUT_BITS.confirm | INPUT_BITS.cancel;
  const pressed = mask & pair;
  // A single face press changes sides. Both or neither stay unchanged.
  return swap && pressed && pressed !== pair ? mask ^ pair : mask;
}

// Eight 45-degree sectors clockwise from +X (screen coordinates: +Y points down).
const DPAD_SECTORS: readonly number[] = [
  INPUT_BITS.right,
  INPUT_BITS.right | INPUT_BITS.down,
  INPUT_BITS.down,
  INPUT_BITS.down | INPUT_BITS.left,
  INPUT_BITS.left,
  INPUT_BITS.left | INPUT_BITS.up,
  INPUT_BITS.up,
  INPUT_BITS.up | INPUT_BITS.right,
];

export const DPAD_DIRECTION_MASK = INPUT_BITS.up | INPUT_BITS.down | INPUT_BITS.left | INPUT_BITS.right;

export function dpadMaskFromVector(dx: number, dy: number, deadzone: number): number {
  if (Math.hypot(dx, dy) < deadzone) return 0;
  const sector = Math.round(Math.atan2(dy, dx) / (Math.PI / 4));
  return DPAD_SECTORS[((sector % 8) + 8) % 8] ?? 0;
}

export const TURBO_FACTORS = [1, 2, 4] as const;
export type TurboFactor = (typeof TURBO_FACTORS)[number];

export function normalizeTurbo(raw: unknown): TurboFactor {
  const value = Number(raw);
  return TURBO_FACTORS.find((factor) => factor === value) ?? 1;
}

const INTERACTIVE_SELECTOR = "input, textarea, select, button, a[href], summary, [contenteditable]";

function isInteractiveTarget(target: EventTarget | null): boolean {
  const el = target as { closest?: (selector: string) => unknown } | null;
  return typeof el?.closest === "function" && el.closest(INTERACTIVE_SELECTOR) !== null;
}

export class KeyboardInput {
  private readonly down = new Map<string, number>();
  private held = 0;
  private pressed = 0;
  private preset: KeyPreset = "modern";

  constructor(target: Window, isBlocked: () => boolean, shortcut?: (event: KeyboardEvent) => void) {
    target.addEventListener("keydown", (ev) => {
      if (ev.defaultPrevented || isBlocked() || isInteractiveTarget(ev.target)) return;
      if (!ev.repeat) shortcut?.(ev);
      if (ev.defaultPrevented || ev.ctrlKey || ev.altKey || ev.metaKey) return;
      const bit = keyCodeMask(ev.code, this.preset);
      if (!bit) return;
      ev.preventDefault();
      if (ev.repeat) return;
      this.down.set(ev.code, bit);
      this.pressed |= bit;
      this.held |= bit;
    });
    target.addEventListener("keyup", (ev) => {
      if (!this.down.delete(ev.code)) return;
      // Simultaneous physical keys may own the same action.
      this.held = 0;
      for (const bit of this.down.values()) this.held |= bit;
    });
    target.addEventListener("blur", () => this.releaseAll());
  }

  get bindings(): readonly KeyBinding[] { return keyboards[this.preset].bindings; }

  setPreset(preset: KeyPreset): void {
    this.releaseAll();
    this.preset = preset;
  }

  mask(): number { return this.held; }

  consume(): number {
    // Retain a short tap until a worker frame can accept it.
    const mask = this.held | this.pressed;
    this.pressed = 0;
    return mask;
  }

  releaseAll(): void {
    this.down.clear();
    this.held = this.pressed = 0;
  }
}

export function describeGamepads(pads: Iterable<(GamepadLike & { id: string; connected: boolean }) | null>): string {
  const names: string[] = [];
  for (const pad of pads) {
    if (pad?.connected) names.push(pad.id);
  }
  return names.length ? `Connected: ${names.join(" | ")}` : "No gamepad connected (press any button on a controller).";
}
