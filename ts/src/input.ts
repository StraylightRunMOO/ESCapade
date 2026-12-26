/**
 * input.ts — DOM event wiring.
 *
 * Keyboard / pointer / clipboard on the host canvas, plus optional mobile
 * IME (hidden textarea) and Apple-style inertial scrollback. Special keys
 * still emit xterm CSI so curses apps keep working.
 */

import type { ESCapade, EscSelMode } from "./escapade.js";
import { ESC_SEL_NORMAL, ESC_SEL_WORD, ESC_SEL_LINE } from "./escapade.js";

/** Standard xterm CSI sequences for cursor + nav keys. */
const CSI_KEY_TABLE: Record<string, string> = {
    ArrowUp:    "\x1b[A",
    ArrowDown:  "\x1b[B",
    ArrowRight: "\x1b[C",
    ArrowLeft:  "\x1b[D",
    Home:       "\x1b[H",
    End:        "\x1b[F",
    PageUp:     "\x1b[5~",
    PageDown:   "\x1b[6~",
    Insert:     "\x1b[2~",
    Delete:     "\x1b[3~",
    F1:         "\x1bOP",
    F2:         "\x1bOQ",
    F3:         "\x1bOR",
    F4:         "\x1bOS",
    F5:         "\x1b[15~",
    F6:         "\x1b[17~",
    F7:         "\x1b[18~",
    F8:         "\x1b[19~",
    F9:         "\x1b[20~",
    F10:        "\x1b[21~",
    F11:        "\x1b[23~",
    F12:        "\x1b[24~",
};

/** UIScrollView decelerationRate.normal: velocity *= 0.998 per millisecond. */
const DECEL_PER_MS = 0.998;
const REST_VELOCITY = 0.02;
const LONG_PRESS_MS = 480;
const SCROLL_SLOP_PX = 8;

export interface InputOptions {
    /** One-finger drag scrolls; long-press selects. Default true. */
    touch?: boolean;
    /** Hidden textarea so mobile OS keyboards can type. Default true. */
    softwareKeyboard?: boolean;
    /** Trackpad pixel remainder + flick momentum on scrollback. Default true. */
    inertialScroll?: boolean;
}

export interface InputHandle {
    focus(): void;
    dispose(): void;
    readonly ime: HTMLTextAreaElement | null;
}

function translateKey(ev: KeyboardEvent): string | null {
    if (ev.key.length === 0 || ev.isComposing)
        return null;

    if (ev.ctrlKey && !ev.altKey && !ev.metaKey && ev.key.length === 1) {
        const ch = ev.key.toLowerCase().charCodeAt(0);
        if (ch >= 0x61 && ch <= 0x7A)
            return String.fromCharCode(ch - 0x60);
    }

    const csi = CSI_KEY_TABLE[ev.key];
    if (csi)
        return csi;

    if (ev.key === "Enter")
        return "\r";
    if (ev.key === "Tab")
        return "\t";
    if (ev.key === "Backspace")
        return "\x7f";
    if (ev.key === "Escape")
        return "\x1b";
    if (ev.key.length === 1)
        return ev.key;
    return null;
}

function sanitizePaste(text: string): string {
    return text.replace(/[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/g, "");
}

function isTouchPointer(ev: PointerEvent): boolean {
    return ev.pointerType === "touch" || ev.pointerType === "pen";
}

export function attachInput(escapade: ESCapade, options: InputOptions = {}): InputHandle {
    const touch = options.touch !== false;
    const softwareKeyboard = options.softwareKeyboard !== false;
    const inertialScroll = options.inertialScroll !== false;
    const canvas = escapade.element;
    const parent = canvas.parentElement ?? document.body;

    canvas.style.touchAction = "none";
    canvas.style.userSelect = "none";

    let ime: HTMLTextAreaElement | null = null;
    if (softwareKeyboard) {
        ime = document.createElement("textarea");
        ime.id = `${canvas.id}-ime`;
        ime.setAttribute("aria-label", "ESCapade terminal");
        ime.setAttribute("autocomplete", "off");
        ime.setAttribute("autocorrect", "off");
        ime.setAttribute("autocapitalize", "off");
        ime.setAttribute("spellcheck", "false");
        ime.setAttribute("enterkeyhint", "enter");
        ime.setAttribute("rows", "1");
        ime.setAttribute("inputmode", "text");
        ime.style.cssText = [
            "position:absolute",
            "left:0",
            "top:0",
            "width:16px",
            "height:16px",
            "opacity:0",
            "border:0",
            "padding:0",
            "margin:0",
            "resize:none",
            "overflow:hidden",
            "caret-color:transparent",
            "pointer-events:none",
            "font-size:16px",
            "z-index:0",
        ].join(";");
        parent.style.position ||= "relative";
        parent.appendChild(ime);
        canvas.tabIndex = -1;
    } else if (!canvas.hasAttribute("tabindex")) {
        canvas.tabIndex = 0;
    }

    const focusIme = (): void => {
        (ime ?? canvas).focus({ preventScroll: true });
    };

    const cellCssHeight = (): number => {
        const rect = canvas.getBoundingClientRect();
        const rows = Math.max(1, escapade.handle.rows());
        return rect.height / rows;
    };

    const hitTest = (clientX: number, clientY: number): { row: number; col: number } => {
        const rect = canvas.getBoundingClientRect();
        const cols = escapade.handle.cols();
        const rows = escapade.handle.rows();
        const col = Math.max(0, Math.min(cols - 1,
            Math.floor((clientX - rect.left) / Math.max(1, rect.width) * cols)));
        const row = Math.max(0, Math.min(rows - 1,
            Math.floor((clientY - rect.top) / Math.max(1, rect.height) * rows)));
        return { row, col };
    };

    let pixelRemain = 0;
    let vel = 0;
    let momRaf = 0;
    let momLast = 0;

    const stopMomentum = (): void => {
        if (momRaf)
            cancelAnimationFrame(momRaf);
        momRaf = 0;
        vel = 0;
    };

    const applyPixels = (dy: number): void => {
        /* Wheel/touch down (positive dy) moves toward the live edge. */
        pixelRemain += dy;
        const cell = cellCssHeight();
        if (cell <= 0)
            return;
        const lines = Math.trunc(pixelRemain / cell);
        if (lines === 0)
            return;
        pixelRemain -= lines * cell;
        const before = escapade.scrollOffset();
        escapade.scrollLines(-lines);
        const after = escapade.scrollOffset();
        if (after === before)
            vel = 0;
    };

    const momentumTick = (now: number): void => {
        const dt = Math.min(32, now - momLast);
        momLast = now;
        vel *= Math.pow(DECEL_PER_MS, dt);
        applyPixels(vel * dt);
        if (Math.abs(vel) < REST_VELOCITY) {
            stopMomentum();
            return;
        }
        momRaf = requestAnimationFrame(momentumTick);
    };

    const kickMomentum = (v: number): void => {
        if (!inertialScroll)
            return;
        vel = v;
        momLast = performance.now();
        if (!momRaf)
            momRaf = requestAnimationFrame(momentumTick);
    };

    let keydownSent = false;
    const sendSeq = (seq: string): void => {
        escapade.scrollEnd();
        escapade.sendKey(seq);
    };

    const onKeyDown = (ev: KeyboardEvent): void => {
        if (ev.shiftKey && (ev.key === "PageUp" || ev.key === "PageDown")) {
            ev.preventDefault();
            stopMomentum();
            escapade.scrollLines((ev.key === "PageUp" ? 1 : -1) * escapade.handle.rows());
            return;
        }
        const seq = translateKey(ev);
        if (seq === null)
            return;
        ev.preventDefault();
        keydownSent = true;
        sendSeq(seq);
    };

    const onBeforeInput = (ev: InputEvent): void => {
        if (ev.isComposing)
            return;
        const type = ev.inputType;
        if (type === "insertLineBreak") {
            ev.preventDefault();
            sendSeq("\r");
            return;
        }
        if (type === "deleteContentBackward") {
            ev.preventDefault();
            sendSeq("\x7f");
            return;
        }
        if (type === "insertText" && ev.data && !keydownSent) {
            ev.preventDefault();
            sendSeq(ev.data);
        }
    };

    const onInput = (): void => {
        if (ime) {
            if (!keydownSent && ime.value.length > 0 && !ime.value.match(/\u200b/))
                sendSeq(ime.value);
            ime.value = "";
        }
        keydownSent = false;
    };

    const onCompositionEnd = (ev: CompositionEvent): void => {
        if (ev.data)
            sendSeq(ev.data);
        if (ime)
            ime.value = "";
        keydownSent = false;
    };

    let dragging = false;
    let reportingDrag = false;
    let selecting = false;
    let scrolling = false;
    let longPress = 0;
    let startX = 0;
    let startY = 0;
    let lastY = 0;
    let lastT = 0;
    let flickV = 0;
    const pointers = new Map<number, { y: number }>();

    const clearLongPress = (): void => {
        if (longPress)
            clearTimeout(longPress);
        longPress = 0;
    };

    const onPointerDown = (ev: PointerEvent): void => {
        if (ev.target !== canvas && ev.target !== ime)
            return;
        canvas.setPointerCapture(ev.pointerId);
        pointers.set(ev.pointerId, { y: ev.clientY });
        /* Focus the IME on pointerup. Focusing here cancels the gesture
           (lost pointer capture) so mouse drags never extend. */
        stopMomentum();
        const { row, col } = hitTest(ev.clientX, ev.clientY);

        if (escapade.mouseMode() & 15) {
            escapade.sendMouse(row, col, ev.button, true);
            reportingDrag = true;
            return;
        }

        const coarse = touch && isTouchPointer(ev);
        startX = ev.clientX;
        startY = ev.clientY;
        lastY = ev.clientY;
        lastT = ev.timeStamp;
        flickV = 0;
        scrolling = false;
        selecting = false;

        if (coarse) {
            if (pointers.size >= 2) {
                clearLongPress();
                scrolling = true;
                return;
            }
            longPress = window.setTimeout(() => {
                longPress = 0;
                selecting = true;
                escapade.selectionBegin(row, col, ESC_SEL_WORD);
            }, LONG_PRESS_MS);
            return;
        }

        if (ev.button === 0) {
            const mode: EscSelMode = ev.detail >= 3 ? ESC_SEL_LINE :
                                    ev.detail === 2 ? ESC_SEL_WORD :
                                                      ESC_SEL_NORMAL;
            escapade.selectionBegin(row, col, mode);
            dragging = true;
        }
    };

    const onPointerMove = (ev: PointerEvent): void => {
        const prev = pointers.get(ev.pointerId);
        if (prev)
            prev.y = ev.clientY;

        if ((escapade.mouseMode() & 12) && (reportingDrag || ev.target === canvas)) {
            const { row, col } = hitTest(ev.clientX, ev.clientY);
            escapade.sendMouse(row, col, 3, false);
            return;
        }

        if (touch && isTouchPointer(ev) && pointers.has(ev.pointerId) && !selecting) {
            const dy = ev.clientY - lastY;
            const dt = Math.max(1, ev.timeStamp - lastT);
            const dist = Math.hypot(ev.clientX - startX, ev.clientY - startY);
            if (!scrolling && dist > SCROLL_SLOP_PX) {
                clearLongPress();
                scrolling = true;
            }
            if (scrolling) {
                ev.preventDefault();
                lastY = ev.clientY;
                lastT = ev.timeStamp;
                flickV = dy / dt;
                applyPixels(-dy);
            }
            return;
        }

        if (!dragging && !selecting)
            return;
        const { row, col } = hitTest(ev.clientX, ev.clientY);
        escapade.selectionExtend(row, col);
    };

    const onPointerUp = (ev: PointerEvent): void => {
        pointers.delete(ev.pointerId);
        clearLongPress();
        const { row, col } = hitTest(ev.clientX, ev.clientY);
        if (reportingDrag) {
            escapade.sendMouse(row, col, ev.button, false);
            reportingDrag = false;
            return;
        }
        if (scrolling) {
            scrolling = false;
            if (inertialScroll && Math.abs(flickV) > REST_VELOCITY)
                kickMomentum(-flickV);
            return;
        }
        if ((ev.button === 0 && dragging) || selecting) {
            dragging = false;
            selecting = false;
            const text = escapade.selectionText();
            if (text.length > 0 && navigator.clipboard)
                void navigator.clipboard.writeText(text).catch(() => { /* permission denied */ });
        }
        const dist = Math.hypot(ev.clientX - startX, ev.clientY - startY);
        if (dist <= SCROLL_SLOP_PX)
            focusIme();
    };

    const onPaste = (ev: ClipboardEvent): void => {
        const text = ev.clipboardData?.getData("text/plain") ?? "";
        if (text.length > 0) {
            ev.preventDefault();
            escapade.sendPaste(sanitizePaste(text));
        }
    };

    const onContextMenu = (ev: MouseEvent): void => {
        ev.preventDefault();
        if (navigator.clipboard) {
            navigator.clipboard.readText().then(text => {
                if (text.length > 0)
                    escapade.sendPaste(sanitizePaste(text));
            }).catch(() => { /* clipboard read denied */ });
        }
    };

    const onWheel = (ev: WheelEvent): void => {
        ev.preventDefault();
        stopMomentum();
        if (escapade.mouseMode() & 15) {
            const { row, col } = hitTest(ev.clientX, ev.clientY);
            escapade.sendMouse(row, col, ev.deltaY < 0 ? 64 : 65, true);
            return;
        }
        let dy = ev.deltaY;
        if (ev.deltaMode === WheelEvent.DOM_DELTA_LINE)
            dy *= cellCssHeight();
        else if (ev.deltaMode === WheelEvent.DOM_DELTA_PAGE)
            dy *= cellCssHeight() * escapade.handle.rows();
        if (inertialScroll)
            applyPixels(dy);
        else
            escapade.scrollLines(dy < 0 ? 3 : -3);
    };

    const keyTarget: HTMLElement = ime ?? canvas;
    canvas.addEventListener("wheel", onWheel, { passive: false });
    canvas.addEventListener("pointerdown", onPointerDown);
    window.addEventListener("pointermove", onPointerMove, { passive: false });
    window.addEventListener("pointerup", onPointerUp);
    window.addEventListener("pointercancel", onPointerUp);
    canvas.addEventListener("contextmenu", onContextMenu);
    keyTarget.addEventListener("keydown", onKeyDown);
    keyTarget.addEventListener("paste", onPaste);
    if (ime) {
        ime.addEventListener("beforeinput", onBeforeInput);
        ime.addEventListener("input", onInput);
        ime.addEventListener("compositionend", onCompositionEnd);
        canvas.addEventListener("keydown", onKeyDown);
        canvas.addEventListener("paste", onPaste);
    }

    const detach = (): void => {
        stopMomentum();
        clearLongPress();
        canvas.removeEventListener("wheel", onWheel);
        canvas.removeEventListener("pointerdown", onPointerDown);
        window.removeEventListener("pointermove", onPointerMove);
        window.removeEventListener("pointerup", onPointerUp);
        window.removeEventListener("pointercancel", onPointerUp);
        canvas.removeEventListener("contextmenu", onContextMenu);
        keyTarget.removeEventListener("keydown", onKeyDown);
        keyTarget.removeEventListener("paste", onPaste);
        if (ime) {
            ime.removeEventListener("beforeinput", onBeforeInput);
            ime.removeEventListener("input", onInput);
            ime.removeEventListener("compositionend", onCompositionEnd);
            canvas.removeEventListener("keydown", onKeyDown);
            canvas.removeEventListener("paste", onPaste);
            ime.remove();
        }
    };
    const unregister = escapade.onDestroy(detach);
    return {
        ime,
        focus: focusIme,
        dispose: () => { unregister(); detach(); },
    };
}
