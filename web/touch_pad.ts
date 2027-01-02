import { DPAD_DIRECTION_MASK, dpadMaskFromVector, INPUT_BITS, type InputName } from "./input.ts";

export interface TouchPadController {
  setVisible(visible: boolean | "paused"): void;
  isVisible(): boolean;
  mask(): number;
  consume(): number;
  releaseAll(): void;
}

// Keep taps that start and finish between worker frames. A cancelled contact never becomes a tap.
export class TouchInput {
  private contacts = new Map<number, { bits: number; sampled: boolean }>();
  private taps = 0;

  press(id: number, bits: number): void {
    if (this.contacts.get(id)?.bits === bits) return;
    if (bits & DPAD_DIRECTION_MASK) this.taps &= ~DPAD_DIRECTION_MASK;
    this.contacts.set(id, { bits, sampled: false });
  }

  release(id: number, cancelled: boolean): void {
    const contact = this.contacts.get(id);
    if (!contact) return;
    if (!cancelled && !contact.sampled) this.taps |= contact.bits;
    this.contacts.delete(id);
  }

  mask(): number {
    let mask = 0;
    for (const contact of this.contacts.values()) mask |= contact.bits;
    return mask;
  }

  consume(): number {
    const mask = this.taps | this.mask();
    this.taps = 0;
    for (const contact of this.contacts.values()) contact.sampled = true;
    return mask;
  }

  clear(): void {
    this.contacts.clear();
    this.taps = 0;
  }
}

function buttonBit(el: HTMLElement): number {
  const name = el.dataset.pad as InputName | undefined;
  return name ? INPUT_BITS[name] ?? 0 : 0;
}

const DPAD_DEADZONE_RATIO = 0.18;

function direction(pad: HTMLElement, event: PointerEvent): number {
  const rect = pad.getBoundingClientRect();
  const dx = event.clientX - rect.left - rect.width / 2;
  const dy = event.clientY - rect.top - rect.height / 2;
  return dpadMaskFromVector(dx, dy, Math.min(rect.width, rect.height) * DPAD_DEADZONE_RATIO / 2);
}

function wirePointers(root: HTMLElement, input: TouchInput, sync: () => void): () => void {
  const dpad = root.querySelector<HTMLElement>(".touch-dpad");
  let directionId: number | undefined;

  root.addEventListener("pointerdown", (event) => {
    if (root.inert || event.button !== 0 || !(event.target instanceof Element)) return;
    const target = event.target.closest<HTMLElement>("[data-pad], .touch-dpad");
    if (!target) return;
    event.preventDefault();
    let bits = buttonBit(target);
    if (dpad?.contains(target)) {
      if (directionId !== undefined) return;
      directionId = event.pointerId;
      bits = direction(dpad, event);
    }
    // A contact can end before capture. Never latch a tap for an expired pointer.
    try {
      root.setPointerCapture?.(event.pointerId);
    } catch (error) {
      if (event.pointerId === directionId) directionId = undefined;
      if (error instanceof DOMException && error.name === "NotFoundError") return;
      throw error;
    }
    input.press(event.pointerId, bits);
    sync();
  });

  root.addEventListener("pointermove", (event) => {
    if (!dpad || event.pointerId !== directionId) return;
    const bits = direction(dpad, event);
    input.press(event.pointerId, bits);
    sync();
  });

  function release(event: PointerEvent): void {
    if (event.pointerId === directionId) directionId = undefined;
    input.release(event.pointerId, event.type !== "pointerup");
    sync();
  }

  window.addEventListener("pointerup", release, true);
  window.addEventListener("pointercancel", release, true);
  root.addEventListener("lostpointercapture", (event) => {
    if (event.target === root) release(event);
  });
  root.addEventListener("contextmenu", (event) => event.preventDefault());
  return () => {
    directionId = undefined;
    input.clear();
    sync();
  };
}

export function createTouchPad(root: HTMLElement, onChange?: (mask: number) => void): TouchPadController {
  const input = new TouchInput();
  const buttons = Array.from(root.querySelectorAll<HTMLElement>("[data-pad]"));
  let shown = 0;
  const releaseAll = wirePointers(root, input, () => {
    const mask = input.mask();
    if (mask === shown) return;
    shown = mask;
    for (const button of buttons) button.classList.toggle("pressed", Boolean(mask & buttonBit(button)));
    onChange?.(mask);
  });
  window.addEventListener("blur", releaseAll);
  window.addEventListener("pagehide", releaseAll);
  window.addEventListener("resize", releaseAll);
  document.addEventListener("visibilitychange", () => { if (document.hidden) releaseAll(); });

  return {
    setVisible(visible) {
      root.classList.toggle("hidden", !visible);
      root.inert = visible !== true;
      if (root.inert) releaseAll();
    },
    isVisible: () => !root.classList.contains("hidden"),
    mask: () => input.mask(),
    consume: () => input.consume(),
    releaseAll,
  };
}
