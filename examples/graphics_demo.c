/*
 * graphics_demo.c — Kitty RGB, sixel, and (when zlib is linked) a 1x1 PNG.
 *
 * Writes a few protocol sequences into a headless terminal and prints the
 * placed overlays. Pipe the same sequences to a Kitty-compatible emulator
 * to see them on screen:
 *
 *   ./graphics_demo --emit | kitty
 */
#include <escapade/escapade.h>
#include <stdio.h>
#include <string.h>

static void dump_images(const esc_terminal *t) {
    size_t n = esc_terminal_image_count(t);
    printf("%zu placement%s\n", n, n == 1 ? "" : "s");
    for (size_t i = 0; i < n; ++i) {
        esc_image_span s;
        memset(&s, 0, sizeof s);
        if (!esc_terminal_image_at(t, i, &s))
            continue;
        printf("  id=%u place=%u %dx%d px at cell (%d,%d) span %dx%d rgba=#%02x%02x%02x\n",
               s.image_id, s.placement_id, s.img_w, s.img_h, s.col, s.row, s.cols, s.rows,
               s.rgba ? s.rgba[0] : 0, s.rgba ? s.rgba[1] : 0, s.rgba ? s.rgba[2] : 0);
    }
}

int main(int argc, char **argv) {
    const char *kitty = "\x1b_Ga=T,f=24,s=2,v=2,i=1,q=2;/wAAAP8AAAD/////\x1b\\";
    const char *sixel = "\x1bPq\"1;1;8;8#1;2;100;0;0#2;2;0;100;0!8~\x1b\\";
    if (argc > 1 && strcmp(argv[1], "--emit") == 0) {
        fputs("Kitty RGB 2x2, then a sixel band:\r\n", stdout);
        fputs(kitty, stdout);
        fputs("\r\n", stdout);
        fputs(sixel, stdout);
        fputs("\r\n", stdout);
        return 0;
    }

    esc_options o;
    esc_options_default(&o);
    o.cols = 40;
    o.rows = 12;
    esc_terminal *t = esc_terminal_create(&o);
    if (!t)
        return 1;
    esc_terminal_write(t, (const uint8_t *)kitty, strlen(kitty));
    esc_terminal_write(t, (const uint8_t *)"\r\n", 2);
    esc_terminal_write(t, (const uint8_t *)sixel, strlen(sixel));
    dump_images(t);
    esc_terminal_destroy(t);
    return 0;
}
