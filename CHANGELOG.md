# Changelog

## 1.0.0-rc4

- CSI `ED 3` (`CSI 3 J`) now clears the live screen and drops scrollback; `ED 2` still clears only the screen.
- CSI `DSR 5` (`CSI 5 n`) emits `\x1b[0n` on the data event channel. `DSR 6` remains a cursor position report.
- CSI `VPA` (`CSI d`) honors origin mode (`DECSET 6`) the same way `CUP` does.
- Optional `ESC_BUILD_TELNET` target (`ESCapade::telnet`) implements `escapade_telnet.h` as a host-pumped POSIX Telnetty client. Native Unix default; off under Emscripten and Windows. The ImGui demo keeps its own Telnetty translation unit.
- C++17 facade wraps the remaining C ABI (`send_key`, mouse, palette, selection, time) and, when linked with `ESCapade::telnet`, `escapade::TelnetSession`.
- Public headers use `ESCAPADE_*` include guards. pkg-config ships `escapade.pc` and, when Telnet is enabled, `escapade-telnet.pc`.
- nlohmann/json is no longer fetched or redistributed.
- Examples: headless grid dump, C++ RAII sample, optional Telnet client, original MIT `demo_reel` (record/play/baud).
- `esc_terminal_text` / `esc_terminal_line_text` dump the drawn viewport as UTF-8 for hosts and screen readers. The browser demo mirrors that text in a hidden ARIA live/log region; the ImGui demo copies it with Ctrl+Shift+T. See `docs/accessibility.md`.
- `examples/gl_terminal.c` (Linux EGL) shows default fonts, fallback faces, coverage AA on/off, and a Shadertoy-style `mainImage`. The browser demo wires `shader_loader.ts` and bundled identity/tint/CRT shaders; `prefers-reduced-motion` freezes `iTime`.
- Browser showcase: live-paced TypeScript demo reel (same scenes as `examples/demo_reel.c`), CRT phosphor default, Pointer Events, hidden IME textarea for software keyboards, and UIScrollView-style inertial scrollback. Coarse pointers get a Type button; `visualViewport` keeps the canvas above the OS keyboard. Page pinch-zoom stays enabled.
- Generated `ts/dist/` artifacts are no longer tracked.
- Optional inline images: Kitty graphics protocol (direct RGB/RGBA/PNG, put, delete, query), iTerm2 OSC 1337 `File=inline=1`, and sixel DCS. `esc_terminal_image_count` / `esc_terminal_image_at` expose placements; GL and WebGL draw them. File-based Kitty transmit is rejected. PNG and `o=z` need zlib. See `docs/vt.md` and `examples/graphics_demo.c`.

## 1.0.0-rc3

C11 core, OpenGL 3.3 / WebGL2 renderers, C++17 facade, TypeScript wrapper, and GLFW/Dear ImGui TELNET demo. See `docs/release/validation.md` for the rc3 evidence matrix.
