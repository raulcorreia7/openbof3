// Multi-touch gamepad overlay with continuous 8-way pointermove D-pad.
import { dpadMaskFromVector, INPUT_BITS, type InputName } from "./input.ts";

export interface TouchPadController {
  setVisible(visible: boolean): void;
  isVisible(): boolean;
  mask(): number;
  releaseAll(): void;
}

const DPAD_DEADZONE_RATIO = 0.18;

function tryCapture(el: HTMLElement, pointerId: number): void {
  try {
    el.setPointerCapture(pointerId);
  } catch {
    // Synthetic events or unsupported environments may reject pointer capture.
  }
}

function readInputBit(el: HTMLElement): number {
  const name = el.dataset.pad as InputName | undefined;
  return name ? INPUT_BITS[name] ?? 0 : 0;
}

function dpadMaskAtPoint(dpadEl: HTMLElement, clientX: number, clientY: number): number {
  const rect = dpadEl.getBoundingClientRect();
  const cx = rect.left + rect.width / 2;
  const cy = rect.top + rect.height / 2;
  const radius = Math.max(1, Math.min(rect.width, rect.height) / 2);
  return dpadMaskFromVector(clientX - cx, clientY - cy, radius * DPAD_DEADZONE_RATIO);
}

interface PadState {
  readonly pointers: Map<number, number>;
  readonly dpadPointers: Set<number>;
  readonly buttons: HTMLElement[];
  currentMask: number;
  visible: boolean;
}

function syncPad(state: PadState, onChange?: (mask: number) => void): void {
  let mask = 0;
  for (const bits of state.pointers.values()) mask |= bits;
  state.currentMask = mask;
  for (const btn of state.buttons) {
    const bit = readInputBit(btn);
    btn.classList.toggle("pressed", Boolean(bit && (mask & bit)));
  }
  onChange?.(mask);
}

function releasePointer(state: PadState, pointerId: number, onChange?: (mask: number) => void): void {
  const removedDpad = state.dpadPointers.delete(pointerId);
  const removedPointer = state.pointers.delete(pointerId);
  if (removedDpad || removedPointer) syncPad(state, onChange);
}

function wireDpad(dpadEl: HTMLElement, state: PadState, onChange?: (mask: number) => void): void {
  const update = (event: PointerEvent): void => {
    state.pointers.set(event.pointerId, dpadMaskAtPoint(dpadEl, event.clientX, event.clientY));
    syncPad(state, onChange);
  };
  dpadEl.addEventListener("pointerdown", (event) => {
    event.preventDefault();
    tryCapture(dpadEl, event.pointerId);
    state.dpadPointers.add(event.pointerId);
    update(event);
  });
  dpadEl.addEventListener("pointermove", (event) => {
    if (!state.dpadPointers.has(event.pointerId)) return;
    event.preventDefault();
    update(event);
  });
  const end = (event: PointerEvent): void => {
    if (!state.dpadPointers.has(event.pointerId)) return;
    event.preventDefault();
    releasePointer(state, event.pointerId, onChange);
  };
  dpadEl.addEventListener("pointerup", end);
  dpadEl.addEventListener("pointercancel", end);
  dpadEl.addEventListener("lostpointercapture", end);
}

function wireButton(btn: HTMLElement, bit: number, state: PadState, onChange?: (mask: number) => void): void {
  btn.addEventListener("pointerdown", (event) => {
    event.preventDefault();
    tryCapture(btn, event.pointerId);
    state.pointers.set(event.pointerId, bit);
    syncPad(state, onChange);
  });
  const end = (event: PointerEvent): void => {
    event.preventDefault();
    releasePointer(state, event.pointerId, onChange);
  };
  btn.addEventListener("pointerup", end);
  btn.addEventListener("pointercancel", end);
  btn.addEventListener("lostpointercapture", end);
}

export function createTouchPad(root: HTMLElement, onChange?: (mask: number) => void): TouchPadController {
  const state: PadState = {
    pointers: new Map(),
    dpadPointers: new Set(),
    buttons: Array.from(root.querySelectorAll<HTMLElement>("[data-pad]")),
    currentMask: 0,
    visible: false,
  };
  const dpadEl = root.querySelector<HTMLElement>(".touch-dpad");
  if (dpadEl) wireDpad(dpadEl, state, onChange);

  for (const btn of state.buttons) {
    if (dpadEl?.contains(btn)) continue;
    const bit = readInputBit(btn);
    if (bit) wireButton(btn, bit, state, onChange);
  }

  const releaseAll = (): void => {
    if (state.pointers.size === 0 && state.dpadPointers.size === 0) return;
    state.pointers.clear();
    state.dpadPointers.clear();
    syncPad(state, onChange);
  };
  window.addEventListener("blur", releaseAll);

  return {
    setVisible(visible: boolean): void {
      state.visible = visible;
      root.classList.toggle("hidden", !visible);
      root.toggleAttribute("inert", !visible);
      if (!visible) releaseAll();
    },
    isVisible: () => state.visible,
    mask: () => state.currentMask,
    releaseAll,
  };
}
