/**
 * ESCapade browser showcase. Boots the WASM module, attaches input
 * (touch / IME / inertial scroll) and screen-reader mirroring, applies
 * the CRT phosphor pass, and plays the original MIT demo reel.
 */

import { ESCapade } from "./escapade.js";
import { attachInput } from "./input.js";
import { attachAccessibility } from "./a11y.js";
import { loadShader, clearShader } from "./shader_loader.js";
import { playDemoReel } from "./demo_reel.js";
import identityShader from "./shaders/identity.glsl?raw";
import tintShader from "./shaders/tint.glsl?raw";
import crtShader from "./shaders/crt.glsl?raw";

const SHADERS: Record<string, string> = {
    identity: identityShader,
    tint: tintShader,
    crt: crtShader,
};

function setStatus(text: string): void {
    const el = document.getElementById("shader-status");
    if (el) el.textContent = text;
}

function prefersReducedMotion(): boolean {
    return typeof matchMedia === "function" &&
        matchMedia("(prefers-reduced-motion: reduce)").matches;
}

function sizeToCanvas(escapade: ESCapade): void {
    escapade.resizeFramebuffer();
    const metrics = escapade.fontMetrics();
    const canvas = escapade.element;
    const cols = Math.max(1, Math.floor(canvas.width / Math.max(1, metrics.width)));
    const rows = Math.max(1, Math.floor(canvas.height / Math.max(1, metrics.height)));
    escapade.resize(cols, rows);
}

function wireVisualViewport(stage: HTMLElement, escapade: ESCapade): void {
    const vv = window.visualViewport;
    const fit = (): void => {
        if (vv) {
            const top = stage.getBoundingClientRect().top;
            const height = Math.max(96, Math.floor(vv.height - Math.max(0, top - vv.offsetTop)));
            stage.style.height = `${height}px`;
            window.scrollTo(0, 0);
        }
        sizeToCanvas(escapade);
    };
    vv?.addEventListener("resize", fit);
    vv?.addEventListener("scroll", fit);
    window.addEventListener("orientationchange", fit);
    fit();
    escapade.onDestroy(() => {
        vv?.removeEventListener("resize", fit);
        vv?.removeEventListener("scroll", fit);
        window.removeEventListener("orientationchange", fit);
    });
}

function wireShaders(escapade: ESCapade, reduced: boolean): void {
    const select = document.getElementById("shader-select") as HTMLSelectElement | null;
    const urlInput = document.getElementById("shader-url") as HTMLInputElement | null;
    const loadBtn = document.getElementById("shader-load") as HTMLButtonElement | null;

    if (reduced) {
        setStatus("prefers-reduced-motion: iTime is frozen; identity pass.");
    } else if (select) {
        const ok = escapade.setCustomShader(crtShader);
        select.value = ok ? "crt" : "";
        setStatus(ok ? "CRT phosphor pass." : "CRT shader failed; default pass kept.");
    }

    select?.addEventListener("change", () => {
        const key = select.value;
        if (!key) {
            clearShader(escapade);
            setStatus("Default pass restored.");
            return;
        }
        const src = SHADERS[key];
        if (!src) return;
        const ok = escapade.setCustomShader(src);
        setStatus(ok ? `Applied ${key} shader.` : `${key} shader failed; previous pass kept.`);
    });

    loadBtn?.addEventListener("click", () => {
        const url = urlInput?.value.trim();
        if (!url) {
            setStatus("Enter a GLSL URL, for example /shaders/crt.glsl");
            return;
        }
        loadShader(escapade, url).then(ok => {
            setStatus(ok ? `Loaded ${url}` : `Compile failed for ${url}; previous pass kept.`);
        }).catch(err => {
            setStatus(String(err));
        });
    });
}

function wireReel(escapade: ESCapade, reduced: boolean, input: { focus(): void }): void {
    const playBtn = document.getElementById("reel-play") as HTMLButtonElement | null;
    const typeBtn = document.getElementById("type-btn") as HTMLButtonElement | null;
    let reelAbort: AbortController | null = null;
    let reelGen = 0;

    const restoreMain = (): void => {
        escapade.write("\x1b[?1049l\x1b[?25h\x1b[0m\x1b[r");
    };

    const runReel = async (): Promise<void> => {
        const gen = ++reelGen;
        reelAbort?.abort();
        const ac = new AbortController();
        reelAbort = ac;
        if (playBtn) playBtn.textContent = "Skip reel";
        setStatus("Playing demo reel…");
        try {
            await playDemoReel(escapade, {
                fps: 20,
                reducedMotion: reduced,
                signal: ac.signal,
            });
            if (gen !== reelGen)
                return;
            setStatus("Demo reel finished. Tap to type, swipe to scroll history.");
        } catch (err) {
            if (gen !== reelGen)
                return;
            if (err instanceof DOMException && err.name === "AbortError") {
                restoreMain();
                setStatus("Demo reel skipped. Tap Type or the canvas to enter text.");
                return;
            }
            setStatus(String(err));
        } finally {
            if (gen === reelGen) {
                if (playBtn) playBtn.textContent = "Play reel";
                reelAbort = null;
            }
        }
    };

    playBtn?.addEventListener("click", () => {
        if (reelAbort)
            reelAbort.abort();
        else
            void runReel();
    });

    typeBtn?.addEventListener("click", () => {
        reelAbort?.abort();
        input.focus();
    });

    void runReel();
}

async function main(): Promise<void> {
    const canvas = document.getElementById("escapade") as HTMLCanvasElement | null;
    const stage = document.getElementById("stage");
    if (!canvas || !stage) throw new Error("missing #escapade canvas or #stage");

    const reduced = prefersReducedMotion();

    const escapade = await ESCapade.create({
        canvas,
        options: { cols: 80, rows: 24, fontSize: 14 },
    });

    escapade.onData(bytes => escapade.write(bytes));
    wireVisualViewport(stage, escapade);
    escapade.observeResize();
    const input = attachInput(escapade);
    attachAccessibility(escapade);
    wireShaders(escapade, reduced);

    escapade.start();
    wireReel(escapade, reduced, input);
    (globalThis as unknown as { escapade?: ESCapade }).escapade = escapade;
}

main().catch(err => {
    console.error("escapade boot failed:", err);
    document.body.innerHTML =
        `<pre style="color:#f55">escapade boot failed: ${String(err)}</pre>`;
});
