/*
 * graphics.h — Kitty / iTerm2 / sixel image store (internal).
 *
 * Images are overlays in live-screen cell coordinates. They shift up when
 * the screen scrolls and are dropped once they leave the top. File-based
 * Kitty transmit (t=f/s/t) is rejected; only direct payloads are decoded.
 */
#ifndef ESC_GRAPHICS_H
#define ESC_GRAPHICS_H

#include "internal.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void esc_graphics_init(esc_terminal *t);
void esc_graphics_free(esc_terminal *t);
void esc_graphics_reset(esc_terminal *t);
void esc_graphics_scroll_up(esc_terminal *t, int32_t count);

/* APC body after the leading 'G'. */
void esc_graphics_apc(esc_terminal *t, const char *data, size_t len);
/* DCS sixel payload after the final 'q'. */
void esc_graphics_sixel(esc_terminal *t, const int32_t *params, int32_t nparams, const char *data,
                        size_t len);
/* OSC 1337 body after "1337;". */
void esc_graphics_iterm(esc_terminal *t, const char *body, size_t len);

size_t esc_graphics_count(const esc_terminal *t);
bool esc_graphics_at(const esc_terminal *t, size_t index, esc_image_span *out);
void esc_graphics_fill_spans(const esc_terminal *t, esc_image_span *out, size_t cap, size_t *n);

#ifdef __cplusplus
}
#endif

#endif /* ESC_GRAPHICS_H */
