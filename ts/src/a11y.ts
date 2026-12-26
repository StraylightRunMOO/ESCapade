/**
 * Screen-reader support for the canvas terminal.
 *
 * WebGL canvases have no accessible text. This module keeps a visually
 * hidden UTF-8 mirror of the viewport (`esc_terminal_text`) plus a live
 * region for the cursor line and bell, following the same split used by
 * xterm.js: pixels stay on the canvas; AT reads the DOM copy.
 */

import type { ESCapade } from "./escapade.js";

const SR_STYLE = [
    "position:absolute",
    "width:1px",
    "height:1px",
    "padding:0",
    "margin:-1px",
    "overflow:hidden",
    "clip:rect(0,0,0,0)",
    "clip-path:inset(50%)",
    "white-space:pre",
    "border:0",
].join(";");

export interface AccessibilityHandle {
    sync(): void;
    dispose(): void;
}

export function attachAccessibility(escapade: ESCapade): AccessibilityHandle {
    const canvas = escapade.element;
    const parent = canvas.parentElement ?? document.body;
    const ime = document.getElementById(`${canvas.id}-ime`);

    const live = document.createElement("div");
    live.id = `${canvas.id}-live`;
    live.setAttribute("aria-live", "polite");
    live.setAttribute("aria-atomic", "true");
    live.setAttribute("aria-relevant", "text");
    live.style.cssText = SR_STYLE;

    const screen = document.createElement("pre");
    screen.id = `${canvas.id}-screen`;
    screen.setAttribute("role", "log");
    screen.setAttribute("aria-label", "Terminal screen");
    screen.setAttribute("aria-relevant", "text");
    screen.style.cssText = SR_STYLE;

    const wrap = document.createElement("div");
    wrap.id = `${canvas.id}-a11y`;
    wrap.append(live, screen);
    parent.appendChild(wrap);

    const describedBy = screen.id;
    if (ime) {
        ime.setAttribute("aria-label", "ESCapade terminal");
        ime.setAttribute("aria-describedby", describedBy);
        canvas.setAttribute("aria-hidden", "true");
        canvas.removeAttribute("aria-label");
        canvas.removeAttribute("aria-describedby");
        canvas.tabIndex = -1;
    } else {
        if (!canvas.getAttribute("aria-label"))
            canvas.setAttribute("aria-label", "ESCapade terminal");
        canvas.setAttribute("aria-describedby", describedBy);
    }

    let lastScreen = "";
    let lastLine = "";
    let raf = 0;

    const sync = (): void => {
        if (raf)
            return;
        raf = requestAnimationFrame(() => {
            raf = 0;
            const next = escapade.text();
            if (next !== lastScreen) {
                lastScreen = next;
                screen.textContent = next;
            }
            const cursor = escapade.cursor();
            const line = escapade.lineText(cursor.row);
            const announcement = `Row ${cursor.row + 1} column ${cursor.col + 1}. ${line}`;
            if (announcement !== lastLine) {
                lastLine = announcement;
                live.textContent = announcement;
            }
        });
    };

    const onEvent = (ev: { kind: string }): void => {
        if (ev.kind === "bell") {
            live.textContent = "Bell";
            lastLine = "Bell";
        }
        sync();
    };
    escapade.onEvent(onEvent);

    const origWrite = escapade.write.bind(escapade);
    escapade.write = (data: string | Uint8Array): void => {
        origWrite(data);
        sync();
    };

    const origDestroy = escapade.destroy.bind(escapade);
    escapade.destroy = (): void => {
        dispose();
        origDestroy();
    };

    const dispose = (): void => {
        if (raf) {
            cancelAnimationFrame(raf);
            raf = 0;
        }
        wrap.remove();
        canvas.removeAttribute("aria-describedby");
        canvas.removeAttribute("aria-hidden");
        ime?.removeAttribute("aria-describedby");
    };

    escapade.onDestroy(dispose);
    sync();
    return { sync, dispose };
}
