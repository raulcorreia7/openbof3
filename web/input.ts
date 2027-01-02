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
  auxNorth: 1 << 8,
  next: 1 << 13,
  previous: 1 << 14,
  auxWest: 1 << 17,
  l2: 1 << 20,
  r2: 1 << 21,
  select: 1 << 22,
  l3: 1 << 23,
  r3: 1 << 24,
} as const;

export type InputName = keyof typeof INPUT_BITS;

export interface KeyBinding {
  readonly input: InputName;
  readonly label: string;
  readonly codes: readonly string[];
  readonly keys: string;
}

// Single source of truth for keyboard handling and the Controls modal keymap.
// Matches the Enhanced/PS1 desktop layout; Escape is reserved for Host Menu / dialogs only.
export const KEY_BINDINGS: readonly KeyBinding[] = [
  { input: "up", label: "D-pad Up", codes: ["ArrowUp"], keys: "Up" },
  { input: "down", label: "D-pad Down", codes: ["ArrowDown"], keys: "Down" },
  { input: "left", label: "D-pad Left", codes: ["ArrowLeft"], keys: "Left" },
  { input: "right", label: "D-pad Right", codes: ["ArrowRight"], keys: "Right" },
  { input: "confirm", label: "Cross (Confirm)", codes: ["KeyZ"], keys: "Z" },
  { input: "cancel", label: "Circle (Cancel)", codes: ["KeyX"], keys: "X" },
  { input: "auxWest", label: "Square", codes: ["KeyA"], keys: "A" },
  { input: "auxNorth", label: "Triangle", codes: ["KeyS"], keys: "S" },
  { input: "previous", label: "L1 (Rotate Left)", codes: ["KeyQ"], keys: "Q" },
  { input: "next", label: "R1 (Rotate Right)", codes: ["KeyW"], keys: "W" },
  { input: "l2", label: "L2", codes: ["Digit1"], keys: "1" },
  { input: "r2", label: "R2", codes: ["Digit2"], keys: "2" },
  { input: "l3", label: "L3", codes: ["Digit3"], keys: "3" },
  { input: "r3", label: "R3", codes: ["Digit4"], keys: "4" },
  { input: "menu", label: "Start", codes: ["Enter"], keys: "Enter" },
  { input: "select", label: "Select", codes: ["Backspace"], keys: "Backspace" },
];

const KEY_BITS: ReadonlyMap<string, number> = new Map(
  KEY_BINDINGS.flatMap((binding) => binding.codes.map((code) => [code, INPUT_BITS[binding.input]] as const)),
);

export function keyCodeMask(code: string): number {
  return KEY_BITS.get(code) ?? 0;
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
  const rlen = Math.hypot(rx, ry);
  if (rlen >= RIGHT_STICK_DEADZONE && Math.abs(rx) >= Math.abs(ry)) {
    mask |= rx < 0 ? INPUT_BITS.previous : INPUT_BITS.next;
  }
  return mask;
}

export function gamepadMask(pad: GamepadLike): number {
  let mask = stickMask(pad.axes);
  GAMEPAD_BUTTONS.forEach((input, index) => {
    if (!input) return;
    const btn = pad.buttons[index];
    const isTrigger = index === 6 || index === 7;
    const active =
      Boolean(btn?.pressed) ||
      (isTrigger && typeof btn?.value === "number" && btn.value >= TRIGGER_DEADZONE);
    if (active) mask |= INPUT_BITS[input];
  });
  return mask;
}

export function pollGamepadMask(pads: Iterable<GamepadLike | null>): number {
  let mask = 0;
  for (const pad of pads) {
    if (pad) mask |= gamepadMask(pad);
  }
  return mask;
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

export interface KeyboardInput {
  mask(): number;
  consume(): number;
  releaseAll(): void;
}

const INTERACTIVE_SELECTOR = "input, textarea, select, button, a[href], summary, [contenteditable]";

function isInteractiveTarget(target: EventTarget | null): boolean {
  const el = target as { closest?: (selector: string) => unknown } | null;
  return typeof el?.closest === "function" && el.closest(INTERACTIVE_SELECTOR) !== null;
}

// Tracks held game keys; ignores typing in form controls and anything `isBlocked` vetoes (open modals).
export function createKeyboardInput(target: Window, isBlocked: () => boolean): KeyboardInput {
  let held = 0;
  let pressed = 0;
  const onDown = (ev: KeyboardEvent): void => {
    const bit = keyCodeMask(ev.code);
    if (!bit || isBlocked() || isInteractiveTarget(ev.target)) return;
    if (!ev.repeat) pressed |= bit;
    held |= bit;
    ev.preventDefault();
  };
  const onUp = (ev: KeyboardEvent): void => {
    held &= ~keyCodeMask(ev.code);
  };
  target.addEventListener("keydown", onDown);
  target.addEventListener("keyup", onUp);
  target.addEventListener("blur", () => {
    held = pressed = 0;
  });
  return {
    mask: () => held,
    consume() {
      // Retain a short tap until a worker frame can accept it.
      const mask = held | pressed;
      pressed = 0;
      return mask;
    },
    releaseAll: () => {
      held = pressed = 0;
    },
  };
}

export function describeGamepads(pads: Iterable<(GamepadLike & { id: string; connected: boolean }) | null>): string {
  const names: string[] = [];
  for (const pad of pads) {
    if (pad?.connected) names.push(pad.id);
  }
  return names.length ? `Connected: ${names.join(" | ")}` : "No gamepad connected (press any button on a controller).";
}
