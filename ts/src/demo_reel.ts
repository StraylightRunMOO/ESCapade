/**
 * Original MIT demo reel for the browser showcase. Same scenes as
 * examples/demo_reel.c: title, plasma, cube, Unicode, DECSTBM, CUP storm.
 * Live-paced so the WASM demo feels like 8088 MPH, not a dump.
 */

import type { ESCapade } from "./escapade.js";

export interface DemoReelOptions {
    fps?: number;
    reducedMotion?: boolean;
    signal?: AbortSignal;
}

function hsvRgb(h: number): [number, number, number] {
    const s = h * 6;
    const i = Math.floor(s);
    const f = s - i;
    const q = Math.round(255 * (1 - f));
    const t = Math.round(255 * f);
    switch (i % 6) {
        case 0: return [255, t, 0];
        case 1: return [q, 255, 0];
        case 2: return [0, 255, t];
        case 3: return [0, q, 255];
        case 4: return [t, 0, 255];
        default: return [255, 0, q];
    }
}

function rgb256(r: number, g: number, b: number): number {
    const clamp = (v: number) => Math.max(0, Math.min(255, v));
    return 16 + Math.floor(clamp(r) * 5 / 255) * 36
             + Math.floor(clamp(g) * 5 / 255) * 6
             + Math.floor(clamp(b) * 5 / 255);
}

function plasmaAt(x: number, y: number, t: number): [number, number, number] {
    const v = Math.sin(x * 0.13 + t) + Math.sin(y * 0.17 + t * 1.31)
            + Math.sin((x + y) * 0.09 + t * 0.7)
            + Math.sin(Math.sqrt(x * x + y * y) * 0.08 + t);
    return hsvRgb((v + 4) * 0.125);
}

function sleep(ms: number, signal?: AbortSignal): Promise<void> {
    if (ms <= 0)
        return Promise.resolve();
    return new Promise((resolve, reject) => {
        const timer = setTimeout(resolve, ms);
        signal?.addEventListener("abort", () => {
            clearTimeout(timer);
            reject(new DOMException("aborted", "AbortError"));
        }, { once: true });
    });
}

class Reel {
    lastFg = -1;
    lastBg = -1;
    constructor(
        readonly write: (s: string) => void,
        readonly cols: number,
        readonly rows: number,
    ) {}

    sgr256(fg: number, bg: number): void {
        if (fg === this.lastFg && bg === this.lastBg)
            return;
        this.write(`\x1b[38;5;${fg};48;5;${bg}m`);
        this.lastFg = fg;
        this.lastBg = bg;
    }

    reset(): void {
        this.write("\x1b[0m");
        this.lastFg = this.lastBg = -1;
    }
}

function plot(grid: string[], cols: number, rows: number, x: number, y: number, ch: string): void {
    if (x >= 0 && y >= 0 && x < cols && y < rows)
        grid[y * cols + x] = ch;
}

function lineTo(grid: string[], cols: number, rows: number,
                x0: number, y0: number, x1: number, y1: number, ch: string): void {
    const dx = Math.abs(x1 - x0);
    const sx = x0 < x1 ? 1 : -1;
    const dy = -Math.abs(y1 - y0);
    const sy = y0 < y1 ? 1 : -1;
    let err = dx + dy;
    let x = x0;
    let y = y0;
    for (;;) {
        plot(grid, cols, rows, x, y, ch);
        if (x === x1 && y === y1)
            break;
        const e2 = err * 2;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
}

export async function playDemoReel(escapade: ESCapade, opts: DemoReelOptions = {}): Promise<void> {
    const fps = opts.fps ?? 20;
    const frameMs = opts.reducedMotion ? 0 : 1000 / fps;
    const signal = opts.signal;
    const cols = escapade.handle.cols();
    const rows = escapade.handle.rows();
    const reel = new Reel(s => escapade.write(s), cols, rows);
    const wait = () => sleep(frameMs, signal);

    reel.write("\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[2J\x1b[H");

    reel.write("\x1b[2J\x1b[H");
    reel.write(`\x1b[1;38;2;120;220;255mESCapade\x1b[0m ${escapade.version()}\r\n`);
    reel.write("\x1b[38;2;255;210;80mANSI DEMO REEL\x1b[0m  —  original MIT stream\r\n");
    reel.write("truecolor  plasma  cube  Unicode  DECSTBM  CUP\r\n\r\n");
    let bar = "";
    for (let c = 0; c < cols; ++c) {
        const [r, g, b] = hsvRgb(c / Math.max(1, cols));
        bar += `\x1b[48;2;${r};${g};${b}m `;
    }
    reel.write(bar);
    reel.reset();
    reel.write("\r\n");
    await wait();

    const plasmaFrames = opts.reducedMotion ? 1 : 24;
    for (let f = 0; f < plasmaFrames; ++f) {
        signal?.throwIfAborted();
        const t = f * 0.18;
        reel.lastFg = reel.lastBg = -1;
        let frame = "";
        for (let row = 0; row < rows; ++row) {
            frame += `\x1b[${row + 1};1H`;
            for (let col = 0; col < cols; ++col) {
                const [ur, ug, ub] = plasmaAt(col, row * 2, t);
                const [lr, lg, lb] = plasmaAt(col, row * 2 + 1, t);
                const fg = rgb256(lr, lg, lb);
                const bg = rgb256(ur, ug, ub);
                if (fg !== reel.lastFg || bg !== reel.lastBg) {
                    frame += `\x1b[38;5;${fg};48;5;${bg}m`;
                    reel.lastFg = fg;
                    reel.lastBg = bg;
                }
                frame += "\u2584";
            }
        }
        reel.write(frame);
        reel.reset();
        await wait();
    }

    const cubeFrames = opts.reducedMotion ? 1 : 32;
    const edges: [number, number][] = [
        [0, 1], [1, 3], [3, 2], [2, 0], [4, 5], [5, 7],
        [7, 6], [6, 4], [0, 4], [1, 5], [2, 6], [3, 7],
    ];
    const cx0 = cols * 0.5;
    const cy0 = rows * 0.5;
    const scaleX = cols * 0.32;
    const scaleY = rows * 0.42;
    for (let f = 0; f < cubeFrames; ++f) {
        signal?.throwIfAborted();
        const ax = f * 0.11;
        const ay = f * 0.17;
        const cx = Math.cos(ax), sx = Math.sin(ax), cy = Math.cos(ay), sy = Math.sin(ay);
        const grid = new Array<string>(cols * rows).fill(" ");
        const px = new Array<number>(8);
        const py = new Array<number>(8);
        for (let i = 0; i < 8; ++i) {
            const x = (i & 1) ? 1 : -1;
            const y = (i & 2) ? 1 : -1;
            const z = (i & 4) ? 1 : -1;
            const y2 = y * cx - z * sx;
            const z2 = y * sx + z * cx;
            const x2 = x * cy + z2 * sy;
            const z3 = -x * sy + z2 * cy + 3.2;
            px[i] = Math.round(cx0 + x2 * scaleX / z3);
            py[i] = Math.round(cy0 - y2 * scaleY / z3);
        }
        for (let e = 0; e < 12; ++e) {
            const a = edges[e]![0];
            const b = edges[e]![1];
            lineTo(grid, cols, rows, px[a]!, py[a]!, px[b]!, py[b]!,
                   e < 4 ? "#" : (e < 8 ? "+" : "*"));
        }
        let cube = "\x1b[H\x1b[38;2;180;255;120m";
        for (let row = 0; row < rows; ++row) {
            cube += grid.slice(row * cols, row * cols + cols).join("");
            if (row + 1 < rows)
                cube += "\r\n";
        }
        reel.write(cube);
        reel.reset();
        await wait();
    }

    reel.write("\x1b[2J\x1b[H");
    reel.write("\x1b[1mUnicode + OSC 8\x1b[0m\r\n");
    reel.write("Combining: cafe\u0301  naive\u0308  a\u030a\r\n");
    reel.write("Arabic: سلام    CJK: 世界\r\n");
    reel.write("Greek: αβγδ   box: ┌─┐ │ └─┘\r\n");
    reel.write("Braille: ⣿⢿⡀  shades: ░▒▓█\r\n");
    reel.write("SGR: \x1b[1mbold\x1b[0m \x1b[3mitalic\x1b[0m \x1b[4munderline\x1b[0m "
             + "\x1b[9mstrike\x1b[0m \x1b[7mreverse\x1b[0m\r\n");
    await wait();

    if (!opts.reducedMotion) {
        reel.write("\x1b[2J\x1b[H");
        reel.write("\x1b[1;38;2;255;200;80mESCapade\x1b[0m  frozen header (DECSTBM)\r\n");
        reel.write("rows 1-2 stay; the region below scrolls.\r\n");
        const bottom = Math.max(3, rows);
        reel.write(`\x1b[3;${bottom}r\x1b[3;1H`);
        for (let i = 0; i < Math.min(48, rows * 3); ++i) {
            signal?.throwIfAborted();
            const idx = 16 + (i * 7) % 216;
            reel.write(`\x1b[38;5;${idx}mstorm ${String(i).padStart(4, "0")}  `
                     + `${i & 1 ? "xxxxxxxx" : "++++++++"}\x1b[0m\r\n`);
            if (i % 3 === 2)
                await wait();
        }
        reel.write("\x1b[r");
    }

    reel.write("\x1b[2J\x1b[H");
    reel.write(`\x1b[1;38;2;120;220;255mESCapade\x1b[0m ${escapade.version()}\r\n\r\n`);
    reel.write("title  plasma  cube  unicode  DECSTBM\r\n");
    reel.write("Tap the canvas to type. Swipe to scroll history.\r\n");
    reel.write("\x1b[?25h");
}
