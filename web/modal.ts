// Accessible focus-trapped modal dialog controller with Escape dismissal and focus restoration.

export interface ModalController {
  open(trigger?: HTMLElement | null): void;
  close(): void;
  isOpen(): boolean;
}

const FOCUSABLE_SELECTOR = [
  'button:not([disabled])',
  'a[href]',
  'input:not([disabled]):not([type="hidden"])',
  'select:not([disabled])',
  'textarea:not([disabled])',
  '[tabindex]:not([tabindex="-1"])',
].join(",");

function listFocusable(container: HTMLElement): HTMLElement[] {
  return Array.from(container.querySelectorAll<HTMLElement>(FOCUSABLE_SELECTOR)).filter(
    (el) => !el.hidden && el.offsetParent !== null,
  );
}

function trapTab(event: KeyboardEvent, container: HTMLElement): void {
  const focusable = listFocusable(container);
  if (!focusable.length) {
    event.preventDefault();
    return;
  }
  const first = focusable[0]!;
  const last = focusable[focusable.length - 1]!;
  const active = document.activeElement as HTMLElement | null;
  if (event.shiftKey && (active === first || !container.contains(active))) {
    event.preventDefault();
    last.focus();
  } else if (!event.shiftKey && (active === last || !container.contains(active))) {
    event.preventDefault();
    first.focus();
  }
}

export function createModal(
  backdrop: HTMLElement,
  options: {
    initialFocus?: HTMLElement | null;
    onOpen?: () => void;
    onClose?: () => void;
  } = {},
): ModalController {
  let openState = false;
  let restoreFocus: HTMLElement | null = null;

  const close = (): void => {
    if (!openState) return;
    openState = false;
    backdrop.classList.add("hidden");
    backdrop.setAttribute("inert", "");
    document.removeEventListener("keydown", onKeyDown, true);
    options.onClose?.();
    restoreFocus?.focus();
    restoreFocus = null;
  };

  const onKeyDown = (event: KeyboardEvent): void => {
    if (!openState) return;
    if (event.key === "Escape") {
      event.preventDefault();
      event.stopPropagation();
      close();
      return;
    }
    if (event.key === "Tab") trapTab(event, backdrop);
  };

  backdrop.addEventListener("click", (event) => {
    if (event.target === backdrop) close();
  });

  return {
    open(trigger?: HTMLElement | null): void {
      if (openState) return;
      restoreFocus = trigger ?? (document.activeElement as HTMLElement | null);
      openState = true;
      backdrop.classList.remove("hidden");
      backdrop.removeAttribute("inert");
      options.onOpen?.();
      document.addEventListener("keydown", onKeyDown, true);
      const target = options.initialFocus ?? listFocusable(backdrop)[0] ?? backdrop;
      target.focus();
    },
    close,
    isOpen: () => openState,
  };
}
