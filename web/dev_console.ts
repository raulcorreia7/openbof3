// Collapsible Web Dev Console backed by _host_web_exec_dev_command.

interface DevCommandReply {
  ok?: boolean;
  command?: string;
  message?: string;
  data?: unknown;
  error?: string;
}

export interface DevConsoleElements {
  readonly form: HTMLFormElement;
  readonly input: HTMLInputElement;
  readonly output: HTMLPreElement;
  readonly quickBar: HTMLElement;
  readonly clearBtn: HTMLButtonElement;
  readonly refreshHelpBtn: HTMLButtonElement;
}

export interface DevConsoleController {
  run(command: string): void;
  loadQuickCommands(): void;
  clear(): void;
}

const MAX_HISTORY = 64;
const MAX_OUTPUT_CHARS = 16000;

function parseReply(raw: string): DevCommandReply {
  try {
    const parsed: unknown = JSON.parse(raw);
    if (typeof parsed === "object" && parsed !== null) return parsed as DevCommandReply;
  } catch {
    // Non-JSON text falls back to message display.
  }
  return { ok: true, message: raw };
}

function formatReply(command: string, raw: string): string {
  const reply = parseReply(raw);
  const status = reply.ok === false ? "ERR" : "OK";
  const lines = [`> ${command} [${status}]`];
  const msg = reply.message || reply.error;
  if (msg) lines.push(msg);
  if (reply.data !== undefined && reply.data !== null) {
    const hasKeys = typeof reply.data !== "object" || Object.keys(reply.data as object).length > 0;
    if (hasKeys) lines.push(JSON.stringify(reply.data, null, 2));
  }
  return `${lines.join("\n")}\n\n`;
}

function extractCommandNames(rawHelpJson: string): string[] {
  const reply = parseReply(rawHelpJson);
  const data = reply.data as { commands?: unknown } | unknown[] | undefined;
  const list = Array.isArray(data) ? data : Array.isArray(data?.commands) ? data.commands : [];
  const names: string[] = [];
  for (const item of list) {
    if (typeof item === "string" && item.trim()) {
      names.push(item.trim());
    } else if (typeof item === "object" && item !== null && "name" in item) {
      const name = String((item as { name: unknown }).name ?? "").trim();
      if (name) names.push(name);
    }
  }
  return names.slice(0, 12);
}

function renderQuickButtons(container: HTMLElement, commands: readonly string[], onRun: (cmd: string) => void): void {
  container.replaceChildren();
  const list = commands.length ? commands : ["help", "status"];
  for (const cmd of list) {
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = "btn btn-sm";
    btn.textContent = cmd;
    btn.addEventListener("click", () => onRun(cmd));
    container.appendChild(btn);
  }
}

export function createDevConsole(
  els: DevConsoleElements,
  exec: (command: string) => string,
  onAfterRun?: () => void,
): DevConsoleController {
  const history: string[] = [];
  let historyIndex = 0;

  const run = (rawCommand: string): void => {
    const command = rawCommand.trim();
    if (!command) return;
    if (history[history.length - 1] !== command) {
      history.push(command);
      if (history.length > MAX_HISTORY) history.shift();
    }
    historyIndex = history.length;
    const text = formatReply(command, exec(command));
    els.output.textContent = `${els.output.textContent ?? ""}${text}`.slice(-MAX_OUTPUT_CHARS);
    els.output.scrollTop = els.output.scrollHeight;
    onAfterRun?.();
  };

  const loadQuickCommands = (): void => {
    renderQuickButtons(els.quickBar, extractCommandNames(exec("help --json")), run);
  };

  els.form.addEventListener("submit", (event) => {
    event.preventDefault();
    const cmd = els.input.value;
    els.input.value = "";
    run(cmd);
  });

  els.input.addEventListener("keydown", (event) => {
    if ((event.key !== "ArrowUp" && event.key !== "ArrowDown") || !history.length) return;
    event.preventDefault();
    historyIndex =
      event.key === "ArrowUp" ? Math.max(0, historyIndex - 1) : Math.min(history.length, historyIndex + 1);
    els.input.value = history[historyIndex] ?? "";
  });

  els.clearBtn.addEventListener("click", () => {
    els.output.textContent = "";
  });
  els.refreshHelpBtn.addEventListener("click", loadQuickCommands);

  return { run, loadQuickCommands, clear: () => { els.output.textContent = ""; } };
}
