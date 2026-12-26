/*
 * Headless C example: feed a short ANSI tour and print the viewport UTF-8.
 *
 *   ./simple_terminal
 */
#include "escapade/escapade.h"

#include <stdio.h>
#include <string.h>

static void dump_grid(const esc_terminal *t) {
    char *utf8 = esc_terminal_text(t);
    if (utf8) {
        fputs(utf8, stdout);
        if (utf8[0] && utf8[strlen(utf8) - 1] != '\n')
            putchar('\n');
        esc_string_free(utf8);
    }
}

static void feed(esc_terminal *t, const char *s) {
    esc_terminal_write(t, (const uint8_t *)s, strlen(s));
}

int main(void) {
    esc_options opts;
    esc_terminal *t;

    esc_options_default(&opts);
    opts.cols = 48;
    opts.rows = 8;
    t = esc_terminal_create(&opts);
    if (!t) {
        fprintf(stderr, "esc_terminal_create failed\n");
        return 1;
    }

    feed(t, "\x1b[1mESCapade\x1b[0m ");
    feed(t, esc_version());
    feed(t, "\r\n\x1b[31mred\x1b[0m \x1b[32mgreen\x1b[0m \x1b[34mblue\x1b[0m\r\n");
    feed(t, "plain text, then a CUP home star:\r\n");
    feed(t, "\x1b[1;40H*\x1b[5;1H");
    feed(t, "ED 2 clears the screen; ED 3 also drops history.\r\n");

    printf("escapade %s — %dx%d\n", esc_version(), esc_terminal_cols(t), esc_terminal_rows(t));
    dump_grid(t);

    esc_terminal_destroy(t);
    return 0;
}
