// Pure strict TypeScript helpers for offline BOF3S1: save strings, QR matrix rendering
// (nearest-neighbor sharp pixels + 4-module white quiet zone), and Web Clipboard access.

export type SaveShareScope = "slot" | "card" | "cards" | "state";

export interface SaveShareExportReply {
  ok?: boolean;
  kind?: string;
  raw_bytes?: number;
  chars?: number;
  card?: number;
  slot?: number;
  card_count?: number;
  share_string?: string;
  qr_pages?: string[];
  error?: string;
}

export interface SaveShareImportReply {
  ok?: boolean;
  kind?: string;
  raw_bytes?: number;
  card?: number;
  slot?: number;
  card_count?: number;
  pending?: boolean;
  qr_received?: number;
  qr_total?: number;
  backup_written?: boolean;
  error?: string;
}

export interface QrMatrixReply {
  ok?: boolean;
  size?: number;
  quiet_zone?: number;
  modules?: string;
  error?: string;
}

export interface Canvas2DLike {
  width: number;
  height: number;
  getContext(contextId: "2d"): {
    fillStyle: string;
    imageSmoothingEnabled?: boolean;
    fillRect(x: number, y: number, w: number, h: number): void;
  } | null;
}

export function renderQrMatrixToCanvas(canvas: Canvas2DLike, qr: QrMatrixReply, pixelScale = 2): boolean {
  if (!qr.ok || !qr.size || !qr.modules || qr.modules.length < qr.size * qr.size) return false;
  const scale = Math.max(1, Math.floor(pixelScale));
  const quiet = Math.max(4, Math.floor(qr.quiet_zone ?? 4));
  const total = qr.size + quiet * 2;
  canvas.width = total * scale;
  canvas.height = total * scale;
  const ctx = canvas.getContext("2d");
  if (!ctx) return false;
  if ("imageSmoothingEnabled" in ctx) ctx.imageSmoothingEnabled = false;
  ctx.fillStyle = "#ffffff";
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  ctx.fillStyle = "#000000";
  for (let y = 0; y < qr.size; y += 1) {
    const rowOffset = y * qr.size;
    for (let x = 0; x < qr.size; x += 1) {
      if (qr.modules.charCodeAt(rowOffset + x) === 49) {
        ctx.fillRect((quiet + x) * scale, (quiet + y) * scale, scale, scale);
      }
    }
  }
  return true;
}

export async function copyTextToClipboard(text: string): Promise<boolean> {
  try {
    if (typeof navigator !== "undefined" && navigator.clipboard?.writeText) {
      await navigator.clipboard.writeText(text);
      return true;
    }
  } catch {
    // Clipboard access may be blocked in sandboxed frames.
  }
  return false;
}

export async function readTextFromClipboard(): Promise<string | null> {
  try {
    if (typeof navigator !== "undefined" && navigator.clipboard?.readText) {
      return await navigator.clipboard.readText();
    }
  } catch {
    // Clipboard read may be denied by permissions policy.
  }
  return null;
}
