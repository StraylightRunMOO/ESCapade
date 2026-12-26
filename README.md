<p align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset=".github/images/logo.png">
  <source media="(prefers-color-scheme: light)" srcset=".github/images/logo.png">
  <img src=".github/images/logo.png" width="380" alt="ESCapade">
</picture>
</p>

# ESCapade

A C11 GPU terminal for people who already have a window, a socket, and a strong opinion about who owns the glyph atlas. We parse the stream, keep the cells, and draw them on OpenGL 3.3 or WebGL2. You keep the event loop. If you wanted a PTY, an SSH client, or a reason to feel good about shipping another Electron terminal, this is not it.

**1.0.0-rc4.** The C core is the record. The C++17 facade, the WASM/TypeScript wrapper, and the ImGui demo sit on top of it. They do not get a private copy of the parser.

<p align="center">
  <img src=".github/images/plasma.gif" alt="Original MIT demo reel plasma through the CRT phosphor pass" width="720">
</p>

<p align="center"><em>Original MIT demo reel, CRT phosphor pass. We generate the stream at runtime so nobody has to launder a copyrighted VT movie into an examples folder.</em></p>

## Quickstart

The shortest path that does something useful. One terminal, some CSI, and a willingness to attach a renderer later.

```c
#include <escapade/escapade.h>

int main(void) {
    esc_options options;
    esc_options_default(&options);
    options.cols = 80;
    options.rows = 24;

    esc_terminal *term = esc_terminal_create(&options);
    if (!term)
        return 1;

    const uint8_t bytes[] = "Hello, \033[1mESCapade\033[0m\r\n";
    esc_terminal_write(term, bytes, sizeof bytes - 1);

    char *utf8 = esc_terminal_text(term);   /* viewport dump; free it */
    /* fwrite(utf8, 1, strlen(utf8), stdout); */
    esc_string_free(utf8);

    esc_terminal_destroy(term);
    return 0;
}
```

That is the entire happy path. Feed bytes. Read cells. Draw when you are ready. We have not invented a new way to talk to a state machine.

Headless dump: `examples/simple_terminal.c`. RAII: `examples/cpp_terminal.cpp`. EGL pbuffer with fonts and a `mainImage`: `examples/gl_terminal.c`.

## What you are looking at

<p align="center">
  <img src=".github/images/browser.png" alt="WASM showcase playing the demo reel with the CRT phosphor shader" width="720">
</p>

<p align="center"><em>Same core, WebGL2, Shadertoy-style <code>mainImage</code>. The canvas is <code>aria-hidden</code>; a hidden live region carries <code>esc_terminal_text</code> so a screen reader has something to read.</em></p>

| Layer | Job |
| --- | --- |
| C11 core | Parser, grid, selection, image store, renderer vtable |
| OpenGL 3.3 / WebGL2 | Instanced glyphs, coverage AA, post-process, image blit |
| C++17 facade | Header-only RAII, `-fno-exceptions -fno-rtti` |
| TypeScript / WASM | Embind, canvas, pointer / IME / inertial scroll |
| ImGui demo | GLFW window, Telnetty I/O, live shader edit |

<p align="center">
  <img src=".github/images/crt.gif" alt="Title card with CRT scanlines" width="49%">
  <img src=".github/images/cube.gif" alt="Rotating ASCII cube" width="49%">
</p>

<p align="center">
  <img src=".github/images/graphics.png" alt="Kitty RGB overlay and sixel color bands" width="720">
</p>

<p align="center"><em>Title card, CUP cube, Kitty RGB + sixel. Direct payloads only. A sequence that says “please open <code>/etc/passwd</code>” is told no.</em></p>

## Fonts, shaders, pictures

ObelMono 1.002 ships in Regular, Bold, Italic, and BoldItalic. FreeType supplies grayscale coverage; HarfBuzz shapes runs inside terminal columns. Fallback faces are an ordered list you copy bytes into. We do not go rummaging through fontconfig on your behalf. Missing coverage produces a visible replacement glyph, which is rude and correct.

```c
#include <escapade/escapade_font.h>

esc_font_set *fonts = esc_font_set_default(14, 2); /* CSS size, device scale */
esc_terminal_set_fonts(term, fonts);               /* retains a reference */
esc_font_set_destroy(fonts);
```

`esc_font_set_add(fonts, bytes, len, ESC_FONT_REGULAR)` appends a face. Matching style first, then Regular. Size or scale changes drop the caches.

Custom post-process is Shadertoy `mainImage`. `iChannel0` is the terminal. `iTime` is whatever you passed to `esc_terminal_set_time`. Identity, tint, and CRT live in `examples/shaders/`. `prefers-reduced-motion` freezes the clock. `esc_renderer_opts.antialias = false` thresholds glyph coverage; it does not invent MSAA.

Inline images are in the core, the same way OSC 8 is:

| Protocol | Sequence | v1 subset |
| --- | --- | --- |
| Kitty | APC `ESC _ G` | Direct RGB / RGBA / PNG, put, delete, query |
| iTerm2 | OSC 1337 `File=inline=1` | Inline PNG |
| sixel | DCS `q` | Palette RGB bands |

PNG and `o=z` need zlib. File-based Kitty transmit (`t=f/s/t`) returns `EINVAL`. Placements live in live-screen cell coordinates, shift up on scroll, and fall off the top. `esc_terminal_image_count` / `esc_terminal_image_at` expose them; both GPU backends blit after the cells.

## C++17

```cpp
#include <escapade/escapade.hpp>

int main() {
    escapade::Terminal term;
    if (!term.valid())
        return 1;
    term.write("Hello\r\n");
#ifdef ESC_HAVE_FONTS
    escapade::FontSet fonts(14, 1);
    term.fonts(fonts);
#endif
}
```

Moves rebind the event callbacks to the new owner. Check `valid()` after creation. The facade does not throw, which is the entire point.

## TypeScript

```ts
import { ESCapade } from "./escapade.js";

const term = await ESCapade.create({ canvas });
term.write("Hello, e\u0301 and 界\r\n");
term.onData(bytes => term.write(bytes));
term.observeResize();
term.start();
```

The wrapper owns the WebGL context and the rAF loop. `destroy()` is idempotent. `addFont` / `setFontSize` for faces and DPI. Input wiring covers keys, drag select, sanitized paste, one-finger scroll, long-press word select, a hidden IME textarea, and UIScrollView-style flick decay. Browser TELNET is not in this release. The bytes still have to come from somewhere you trust.

## Build

CMake 3.16+, a C11 compiler, a C++17 compiler, Python 3. Native GPU builds want OpenGL development libraries. Dependencies are pinned and fetched. None of this is exotic. If it fails to build, the problem is probably local.

```sh
cmake -S . -B build -DESC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

```sh
# GLFW + ImGui demo
cmake -S . -B build-demo -DESC_BUILD_IMGUI_DEMO=ON
cmake --build build-demo -j
./build-demo/apps/imgui_demo/escapade_demo --connect tcp://towel.blinkenlights.nl:23
```

Linux defaults to suspenders.h + io_uring and wants liburing ≥ 2.0. `-DESC_USE_SUSPENDERS=OFF` is the blocking-socket worker, including on macOS. Drag selects. Ctrl+Shift+C copies, Ctrl+Shift+V pastes, Ctrl+Shift+T copies the viewport UTF-8 because GLFW has no accessibility tree.

```sh
# WASM + Vite showcase
npm ci --prefix ts
emcmake cmake -S . -B build-wasm -DESC_BUILD_WASM=ON -DESC_BUILD_EXAMPLES=OFF
PATH="$PWD/ts/node_modules/.bin:$PATH" cmake --build build-wasm -j
npm run dev --prefix ts -- --host 127.0.0.1
```

Headless, no FreeType, no GL:

```sh
cmake -S . -B build-headless -DESC_BUILD_GL_RENDERER=OFF -DESC_BUILD_FONTS=OFF
cmake --build build-headless -j
```

| Option | Default | Effect |
| --- | --- | --- |
| `ESC_BUILD_EXAMPLES` | ON | C/C++ samples, including `demo_reel` |
| `ESC_BUILD_TESTS` | OFF | C11 suite |
| `ESC_BUILD_IMGUI_DEMO` | OFF | GLFW + Dear ImGui TELNET client |
| `ESC_BUILD_WASM` | OFF | Embind + WASM (Emscripten toolchain) |
| `ESC_BUILD_GL_RENDERER` | ON native | OpenGL 3.3 backend |
| `ESC_BUILD_FONTS` | ON | FreeType + HarfBuzz + bundled ObelMono |
| `ESC_BUILD_TELNET` | ON Unix | Host-pumped POSIX Telnetty helper |
| `ESC_USE_SUSPENDERS` | ON Linux | io_uring coroutine net loop for the demo |
| `ESC_FETCH_SHADERS` | OFF | Optional ghostty-shaders pack |
| `ESC_FUZZ` | OFF | libFuzzer harnesses |

### Consume it

```cmake
find_package(ESCapade 1 REQUIRED)
target_link_libraries(my_terminal PRIVATE ESCapade::escapade)
if(TARGET ESCapade::telnet)
    target_link_libraries(my_terminal PRIVATE ESCapade::telnet)
endif()
```

Font-enabled packages pull in the pinned FreeType/HarfBuzz static libs. A font-enabled consumer needs a C++ linker for HarfBuzz even if its own sources are C. pkg-config names are `escapade` and, when Telnet is on, `escapade-telnet`. `python3 tools/check_install.py` walks an install prefix and complains when the layout is wrong.

### Examples

| Program | What it shows |
| --- | --- |
| `simple_terminal` | ANSI tour, viewport UTF-8 dump |
| `cpp_terminal` | C++17 RAII facade |
| `demo_reel` | Original MIT stream: truecolor, plasma, cube, Unicode, DECSTBM, CUP storm. `--live --fps N`, `--record`, `--play`, `--baud` |
| `gl_terminal` | Linux EGL pbuffer: fonts, AA on/off, `mainImage`, optional PPM |
| `graphics_demo` | Kitty RGB + sixel placements; `--emit` writes the sequences |
| `telnet_client` | Host-pumped POSIX client over [Telnetty](https://github.com/StraylightRunMOO/telnetty.h) C 1.2.1 |

`demo_reel` is the compressed embed. `--record \| gzip` is a local snapshot. Do not vendor classic VT movies.

## Operational rules

**One terminal, one thread.** An `esc_terminal` and its font sets stay on the thread that created them. Network callbacks enqueue; the GUI thread writes. Independent terminals do not share allocator TLS. The suspenders demo scheduler hosts one active network session per process. The thread backend will happily open several, which is how you find out whether you meant to.

**You own the renderer.** Create it against a current GL context, attach it, detach it before destroying the terminal. The core does not make a window for you.

**Borrowed pointers.** Event payloads, cell pointers, and OSC 8 URIs are valid until the next mutation or the end of the callback. Copy them if you need them later. A callback must not destroy or reenter the terminal that is firing it. Free `esc_terminal_text`, `esc_terminal_line_text`, and selection strings with `esc_string_free`.

**History is RAM.** Default scrollback is 10,000 Halyard records in per-line Memento arenas. `scroll_max` is the ring. Creation refuses more than a million lines. There is no `/tmp` pager in this release. Main-screen resize reflows soft-wrapped paragraphs across screen and history; alternate screens keep grid resize. Selection is cleared on reflow because pretending otherwise is how you ship a corrupt clipboard.

**Treat peer content as input.** CSI/OSC bodies are bounded and malformed sequences recover, but the payload still came off the wire. OSC 52 emits a clipboard *request* event; you decide whether to touch the system clipboard. OSC 8 keeps at most 256 URI targets; when the table is full, new links stay untagged so existing cells cannot change their destinations.

**Images do not read the disk.** Direct Kitty/iTerm2/sixel payloads only. Query replies are `\x1b_Gi=ID;OK\|ENOENT\|EINVAL\x1b\\`.

## Out of this release

PTY / local shell, SSH, browser TELNET bridging, paragraph bidi, color emoji, Kitty animation and Unicode placeholders, sixel HLS, a Windows GUI, and a macOS kqueue suspenders backend. Unhandled CSI, ESC, and OSC drop and the parser returns to ground. The implemented subset is the contract in [docs/vt.md](docs/vt.md).

macOS and remote CI sign-off are still pending. This tag does not claim 1.0.0.

## Where to look next

- `include/escapade/escapade.h` — public C11 API
- `include/escapade/escapade.hpp` — C++17 facade
- `include/escapade/escapade_renderer.h` — vtable both GPU backends implement
- `include/escapade/escapade_telnet.h` — optional host-pumped POSIX helper
- [docs/vt.md](docs/vt.md) — implemented sequences
- [docs/accessibility.md](docs/accessibility.md) — viewport dump, ARIA, native AT limits
- [docs/release/validation.md](docs/release/validation.md) — what has been run, and what has not
- [CHANGELOG.md](CHANGELOG.md) — this candidate

The headers are the API reference. The examples are how the pieces fit without a tour through ECMA-48 first. We read it so you do not have to.

## License

ESCapade is [MIT](LICENSE). Keep the notice with redistributed copies. Bundled ObelMono remains OFL; attribution lives in `assets/fonts/OFL.txt`. Third-party notices are under `licenses/`. If you improve it, send the patch. If you do not, that is also fine.
