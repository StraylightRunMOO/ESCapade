#define _POSIX_C_SOURCE 200809L
/*
 * Optional POSIX Telnet client using ESCapade::telnet.
 *
 *   ./telnet_client [host [port]]
 *
 * Default: towel.blinkenlights.nl:23. Pumps for a few seconds, then dumps
 * the screen. Link with ESCapade::telnet (ESC_BUILD_TELNET=ON).
 */
#include "escapade/escapade.h"
#include "escapade/escapade_telnet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void nap_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void dump_grid(const esc_terminal *t) {
    int32_t rows = esc_terminal_rows(t);
    int32_t cols = esc_terminal_cols(t);
    int32_t r, c;
    for (r = 0; r < rows; ++r) {
        for (c = 0; c < cols; ++c) {
            const esc_cell *cell = esc_terminal_cell_at(t, r, c);
            uint32_t cp = (cell && cell->width != 0 && cell->codepoint) ? cell->codepoint : ' ';
            putchar(cp < 128u ? (char)cp : '?');
        }
        putchar('\n');
    }
}

int main(int argc, char **argv) {
    esc_options topts;
    esc_telnet_opts nopts;
    esc_terminal *term;
    esc_telnet_session *session;
    int i;

    esc_options_default(&topts);
    topts.cols = 80;
    topts.rows = 24;
    term = esc_terminal_create(&topts);
    if (!term) {
        fprintf(stderr, "esc_terminal_create failed\n");
        return 1;
    }

    esc_telnet_opts_default(&nopts);
    nopts.host = argc > 1 ? argv[1] : "towel.blinkenlights.nl";
    nopts.port = (uint16_t)(argc > 2 ? atoi(argv[2]) : 23);
    session = esc_telnet_open(&nopts);
    if (!session) {
        fprintf(stderr, "esc_telnet_open(%s:%u) failed\n", nopts.host, (unsigned)nopts.port);
        esc_terminal_destroy(term);
        return 1;
    }
    esc_telnet_notify_resize(session, topts.cols, topts.rows);

    for (i = 0; i < 400; ++i) {
        if (!esc_telnet_pump(session, term))
            break;
        nap_ms(10);
    }

    printf("escapade %s — %s:%u\n", esc_version(), nopts.host, (unsigned)nopts.port);
    dump_grid(term);
    esc_telnet_close(session);
    esc_terminal_destroy(term);
    return 0;
}
