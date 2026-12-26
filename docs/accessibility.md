# Accessibility

GPU terminals draw glyphs into a canvas or framebuffer. Screen readers cannot
read those pixels. ESCapade therefore exports the drawn viewport as UTF-8 and
lets each host present that string to assistive technology.

## Core API

```c
char *esc_terminal_text(const esc_terminal *t);          /* full viewport */
char *esc_terminal_line_text(const esc_terminal *t, int32_t row);
void  esc_string_free(char *s);
```

`esc_terminal_text` matches what the renderer draws: it respects `scroll_offset`,
includes combining marks and wide-glyph lead cells, skips continuation cells,
joins rows with `'\n'`, and omits trailing ASCII spaces on each row. Cursor
coordinates come from `esc_terminal_get_cursor`. Selection text remains
`esc_terminal_selection_text`.

The C++ facade exposes `Terminal::text()` and `Terminal::line_text(row)`.
Embind / TypeScript expose `text()` and `lineText(row)`.

This is the integration point for AT-SPI2 (Linux), NSAccessibility (macOS),
and UI Automation (Windows). ESCapade does not ship those bridges in v1.

## Browser demo

A WebGL canvas has no accessible text. `ts/src/a11y.ts` keeps a visually hidden
DOM mirror:

- A hidden IME `<textarea id="escapade-ime">` is the keyboard target
  (`aria-label="ESCapade terminal"`). Mobile OS keyboards need a real field;
  a canvas cannot open them.
- The canvas is `aria-hidden="true"` so AT does not treat the WebGL surface
  as a second widget.
- A `role="log"` `<pre>` holds the current `text()` dump (`aria-describedby`
  from the IME field).
- An `aria-live="polite"` region announces the cursor line (and "Bell").
- `prefers-reduced-motion: reduce` freezes `iTime` at 0 so post-process
  shaders do not animate, and the demo reel skips timed frames.

Browse the hidden screen text in the accessibility tree, or inspect
`#escapade-screen` in devtools. Keyboard input lands on the IME field.
Page zoom is not locked (`maximum-scale` is unset).

This is the xterm.js-style split (pixels vs. DOM copy). It is not a full
virtual buffer with per-cell roles, and it does not implement caret browsing
inside the canvas.

## Native demo (GLFW / Dear ImGui)

GLFW and Dear ImGui do not publish an accessibility tree. Orca, VoiceOver,
and NVDA therefore cannot read the OpenGL widget directly.

The demo exposes the same dump:

- **Screen text** window (menu bar) shows `esc_terminal_text`.
- **Ctrl+Shift+T** copies that UTF-8 to the clipboard so it can be pasted
  into an accessible editor.
- Ctrl+Shift+C still copies the mouse selection.

Hosts that need a real AT tree should:

1. Poll or invalidate on `ESC_EV_CURSOR`, `ESC_EV_SCROLL`, `ESC_EV_BELL`,
   and after `esc_terminal_write`.
2. Feed `esc_terminal_text` / `esc_terminal_line_text` into the platform
   AccessibleText (or equivalent) for the widget.
3. Map `esc_terminal_get_cursor` to caret offset.
4. Forward keystrokes from the AT focus target into `esc_terminal_send_key`.

## What v1 does not include

- AT-SPI2, NSAccessibility, or UIA implementations
- Braille routing
- Per-attribute (bold/color) speech
- Paragraph bidi reordering (the dump is storage order)
- A Windows GUI

See [vt.md](vt.md) for the implemented control sequences.
