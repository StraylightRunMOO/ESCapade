# Implemented VT / ANSI subset (v1)

ESCapade is an xterm-256-oriented terminal core, not a full VT520. Unhandled CSI, ESC, and OSC sequences are dropped and the parser returns to ground. This list is the v1 contract.

## C0 controls

| Byte | Name | Behavior |
| --- | --- | --- |
| `BEL` | Bell | `ESC_EV_BELL` |
| `BS` | Backspace | Column − 1 |
| `HT` | Tab | Next 8-column stop |
| `LF` `VT` `FF` | Line feed | Index / wrap |
| `CR` | Carriage return | Column 0 |
| `ESC` | Escape | Starts ESC / CSI / OSC |

## CSI cursor and edit

| Sequence | Name | Notes |
| --- | --- | --- |
| `CSI n A/B/C/D` | CUU/CUD/CUF/CUB | Relative cursor |
| `CSI n E/F` | CNL/CPL | Next/previous line, column 0 |
| `CSI n G` | CHA | Absolute column |
| `CSI r ; c H` `CSI r ; c f` | CUP / HVP | Origin mode offsets the row |
| `CSI n J` | ED | 0 to end, 1 to start, 2 screen, **3 screen + history** |
| `CSI n K` | EL | 0 to EOL, 1 to BOL, 2 line |
| `CSI n L/M` | IL/DL | Insert/delete lines in the scroll region |
| `CSI n P` | DCH | Delete characters |
| `CSI n X` | ECH | Erase characters, cursor stays |
| `CSI n @` | ICH | Insert blank characters |
| `CSI n d` | VPA | Absolute row; origin mode offsets like CUP |
| `CSI n ; m r` | DECSTBM | Scroll region; homes the cursor |
| `CSI s` `CSI u` | Save/restore cursor | ANSI.SYS |
| `CSI 6 n` | DSR / CPR | `\x1b[row;colR` |
| `CSI 5 n` | DSR status | `\x1b[0n` |

## Modes

| Sequence | Name |
| --- | --- |
| `CSI 4 h/l` | IRM insert |
| `CSI ? 6 h/l` | DECOM origin |
| `CSI ? 7 h/l` | DECAWM autowrap |
| `CSI ? 25 h/l` | DECTCEM cursor visible |
| `CSI ? 47/1047/1049 h/l` | Alternate screen |
| `CSI ? 1048 h/l` | Save/restore cursor |
| `CSI ? 2004 h/l` | Bracketed paste |
| `CSI ? 9/1000/1002/1003/1006/1015 h/l` | Mouse reporting |

## SGR

Attributes: bold, dim, italic, underline (single/double/curly), blink, reverse, hidden, strikethrough. Colors: 16-color, 256-color (`38;5` / `48;5`), truecolor (`38;2` / `48;2`), default fg/bg.

## ESC (7-bit)

`ESC 7` / `ESC 8` DECSC/DECRC, `ESC D` IND, `ESC E` NEL, `ESC M` RI, `ESC c` RIS.

## OSC

| Code | Behavior |
| --- | --- |
| 0, 1, 2 | Window title (`ESC_EV_TITLE`) |
| 4 | Palette set (`#RGB`, `#RRGGBB`, `rgb:`) |
| 8 | Hyperlink (`ESC_EV` via `esc_terminal_hit_test_uri`) |
| 10, 11, 12 | Default fg / bg / cursor |
| 52 | Clipboard set event (queries ignored) |
| 104, 110, 111, 112 | Palette / default color reset |

## Inline images

Direct payloads only. File paths, shared memory, and temp-file Kitty transmit (`t=f` / `t=s` / `t=t`) are rejected. Placements live in live-screen cell coordinates, shift up when the screen scrolls, and are dropped by RIS / `esc_terminal_reset`. Query them with `esc_terminal_image_count` / `esc_terminal_image_at`. The GL and WebGL backends draw the overlays after the glyph pass.

| Sequence | Behavior |
| --- | --- |
| APC `ESC _ G … ST` | Kitty graphics. Direct `t=d` RGB (`f=24`), RGBA (`f=32`), and PNG (`f=100` when zlib is linked). Actions `t` / `T` / `p` / `d` / `q`. Chunked `m=1`. Compression `o=z` when zlib is linked. Quiet `q`. Cursor hold `C=1`. |
| OSC `1337 ; File=inline=1 … : <b64>` | iTerm2 inline file. PNG only (zlib). `width` / `height` are cell spans. Non-inline File= is ignored so the host disk is never written. |
| DCS `q` sixel | Sixel raster. RGB palette (`# Pc ; 2 ; r ; g ; b` in 0–100), repeats (`!`), CR (`$`), LF (`-`). P2=1 keeps zero bits transparent. |

## Explicitly out of v1

SU/SD, DA, REP, paragraph bidi, color emoji, PTY/local shells, SSH, browser TELNET bridging, Windows GUI, macOS kqueue suspenders, Kitty animation frames, Unicode image placeholders, sixel HLS palette (`Pu=1`).
