#define _POSIX_C_SOURCE 200809L
/*
 * Original MIT demo reel: a compact ANSI/UTF-8 generator in the spirit of
 * 8088 MPH (dense, timed, pushing the medium). 8088 MPH itself is a CGA
 * program, not a terminal recording. Classic VT movies (globe.vt, the
 * blinkenlights Star Wars ASCII, Nyan Cat frames) are copyrighted or
 * LICENSE UNKNOWN, so this example generates the stream at runtime — that
 * generator is the compressed embed.
 *
 *   ./demo_reel                  turbo: all scenes, stats + viewport dump
 *   ./demo_reel --live --fps 15  paced playback of the generator
 *   ./demo_reel --record out.ans
 *   ./demo_reel --play out.ans --baud 9600
 *
 * --record | gzip is a local snapshot. Do not vendor copyrighted captures.
 * Sequences stay inside the v1 VT subset in docs/vt.md.
 */
#include "escapade/escapade.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define REEL_COLS 80
#define REEL_ROWS 24

typedef struct {
    esc_terminal *term;
    FILE *record;
    int baud;
    int fps;
    size_t bytes;
    size_t frames;
    size_t pending;
    int last_fg;
    int last_bg;
} reel;

static void nap_ns(int64_t ns) {
    struct timespec ts;
    if (ns <= 0)
        return;
    ts.tv_sec = (time_t)(ns / 1000000000LL);
    ts.tv_nsec = (long)(ns % 1000000000LL);
    nanosleep(&ts, NULL);
}

static void pace(reel *r, size_t n) {
    if (r->baud <= 0)
        return;
    r->pending += n;
    if (r->pending < 32)
        return;
    /* 8N1: ten bit times per byte. */
    nap_ns((int64_t)((double)r->pending * 1.0e10 / (double)r->baud));
    r->pending = 0;
}

static void emit(reel *r, const void *data, size_t n) {
    const char *s = (const char *)data;
    if (!n)
        n = strlen(s);
    esc_terminal_write(r->term, (const uint8_t *)s, n);
    if (r->record)
        fwrite(s, 1, n, r->record);
    r->bytes += n;
    pace(r, n);
}

static void emitf(reel *r, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0)
        emit(r, buf, (size_t)n);
}

static void frame_wait(reel *r) {
    r->frames++;
    if (r->pending && r->baud > 0) {
        nap_ns((int64_t)((double)r->pending * 1.0e10 / (double)r->baud));
        r->pending = 0;
    }
    if (r->fps > 0)
        nap_ns(1000000000LL / r->fps);
}

static int clampi(int v, int lo, int hi) {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static int rgb256(int r, int g, int b) {
    r = clampi(r, 0, 255);
    g = clampi(g, 0, 255);
    b = clampi(b, 0, 255);
    return 16 + (r * 5 / 255) * 36 + (g * 5 / 255) * 6 + (b * 5 / 255);
}

static void hsv_rgb(float h, int *r, int *g, int *b) {
    float s = h * 6.0f;
    int i = (int)s;
    float f = s - (float)i;
    int p = 0;
    int q = (int)(255.0f * (1.0f - f));
    int t = (int)(255.0f * f);
    if (i < 0)
        i = 0;
    switch (i % 6) {
    case 0:
        *r = 255;
        *g = t;
        *b = p;
        break;
    case 1:
        *r = q;
        *g = 255;
        *b = p;
        break;
    case 2:
        *r = p;
        *g = 255;
        *b = t;
        break;
    case 3:
        *r = p;
        *g = q;
        *b = 255;
        break;
    case 4:
        *r = t;
        *g = p;
        *b = 255;
        break;
    default:
        *r = 255;
        *g = p;
        *b = q;
        break;
    }
}

static void plasma_at(int x, int y, float t, int *r, int *g, int *b) {
    float fx = (float)x;
    float fy = (float)y;
    float v = sinf(fx * 0.13f + t) + sinf(fy * 0.17f + t * 1.31f) +
              sinf((fx + fy) * 0.09f + t * 0.7f) +
              sinf(sqrtf(fx * fx + fy * fy) * 0.08f + t);
    hsv_rgb((v + 4.0f) * 0.125f, r, g, b);
}

static void sgr256(reel *r, int fg, int bg) {
    if (fg == r->last_fg && bg == r->last_bg)
        return;
    emitf(r, "\x1b[38;5;%d;48;5;%dm", fg, bg);
    r->last_fg = fg;
    r->last_bg = bg;
}

static void sgr_reset(reel *r) {
    emit(r, "\x1b[0m", 0);
    r->last_fg = -1;
    r->last_bg = -1;
}

static void scene_setup(reel *r) {
    emit(r, "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[2J\x1b[H", 0);
}

static void scene_title(reel *r) {
    int c, red, green, blue;
    emit(r, "\x1b[2J\x1b[H", 0);
    emitf(r, "\x1b[1;1H\x1b[1;38;2;120;220;255mESCapade\x1b[0m %s\r\n", esc_version());
    emit(r, "\x1b[38;2;255;210;80mANSI DEMO REEL\x1b[0m  —  original MIT stream\r\n", 0);
    emit(r, "truecolor  256-color  CUP  DECSTBM  OSC 8  UTF-8  alt screen\r\n\r\n", 0);
    emit(r, "Runtime generation is the compressed embed (8088 MPH analog).\r\n", 0);
    emit(r, "Stay inside docs/vt.md. Do not vendor copyrighted VT movies.\r\n\r\n", 0);
    for (c = 0; c < REEL_COLS; ++c) {
        hsv_rgb((float)c / (float)REEL_COLS, &red, &green, &blue);
        emitf(r, "\x1b[48;2;%d;%d;%dm ", red, green, blue);
    }
    sgr_reset(r);
    emit(r, "\r\n", 0);
    frame_wait(r);
}

static void scene_plasma(reel *r, int nframes) {
    int f, row, col, ur, ug, ub, lr, lg, lb;
    r->last_fg = r->last_bg = -1;
    for (f = 0; f < nframes; ++f) {
        float t = (float)f * 0.18f;
        emit(r, "\x1b[H", 0);
        r->last_fg = r->last_bg = -1;
        for (row = 0; row < REEL_ROWS; ++row) {
            emitf(r, "\x1b[%d;1H", row + 1);
            for (col = 0; col < REEL_COLS; ++col) {
                plasma_at(col, row * 2, t, &ur, &ug, &ub);
                plasma_at(col, row * 2 + 1, t, &lr, &lg, &lb);
                sgr256(r, rgb256(lr, lg, lb), rgb256(ur, ug, ub));
                emit(r, "\xE2\x96\x84", 3); /* U+2584 lower half block */
            }
        }
        frame_wait(r);
    }
    sgr_reset(r);
}

static void plot(char *grid, int x, int y, char ch) {
    if ((unsigned)x < (unsigned)REEL_COLS && (unsigned)y < (unsigned)REEL_ROWS)
        grid[y * REEL_COLS + x] = ch;
}

static void line_to(char *grid, int x0, int y0, int x1, int y1, char ch) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plot(grid, x0, y0, ch);
        if (x0 == x1 && y0 == y1)
            break;
        {
            int e2 = err * 2;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
    }
}

static void scene_cube(reel *r, int nframes) {
    static const int edges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
                                     {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    int f, e, i, row;
    char grid[REEL_COLS * REEL_ROWS];
    int px[8], py[8];

    emit(r, "\x1b[2J", 0);
    for (f = 0; f < nframes; ++f) {
        float ax = (float)f * 0.11f;
        float ay = (float)f * 0.17f;
        float cx = cosf(ax), sx = sinf(ax), cy = cosf(ay), sy = sinf(ay);
        memset(grid, ' ', sizeof grid);
        for (i = 0; i < 8; ++i) {
            float x = (i & 1) ? 1.0f : -1.0f;
            float y = (i & 2) ? 1.0f : -1.0f;
            float z = (i & 4) ? 1.0f : -1.0f;
            float y2 = y * cx - z * sx;
            float z2 = y * sx + z * cx;
            float x2 = x * cy + z2 * sy;
            float z3 = -x * sy + z2 * cy + 3.2f;
            px[i] = (int)(40.0f + x2 * 26.0f / z3);
            py[i] = (int)(12.0f - y2 * 11.0f / z3);
        }
        for (e = 0; e < 12; ++e)
            line_to(grid, px[edges[e][0]], py[edges[e][0]], px[edges[e][1]], py[edges[e][1]],
                    e < 4 ? '#' : (e < 8 ? '+' : '*'));
        emit(r, "\x1b[H\x1b[38;2;180;255;120m", 0);
        for (row = 0; row < REEL_ROWS; ++row) {
            emit(r, grid + row * REEL_COLS, (size_t)REEL_COLS);
            if (row + 1 < REEL_ROWS)
                emit(r, "\r\n", 2);
        }
        sgr_reset(r);
        frame_wait(r);
    }
}

static void scene_unicode(reel *r) {
    emit(r, "\x1b[2J\x1b[H", 0);
    emit(r, "\x1b[1mUnicode + OSC 8\x1b[0m  (original sampler, not a third-party dump)\r\n", 0);
    emit(r, "Combining: cafe\xcc\x81  naive\xcc\x88  a\xcc\x8a\r\n", 0);
    emit(r, "Arabic: \xd8\xb3\xd9\x84\xd8\xa7\xd9\x85    CJK: \xe4\xb8\x96\xe7\x95\x8c  \xe7\x95\x8c\r\n", 0);
    emit(r, "Greek: \xce\xb1\xce\xb2\xce\xb3\xce\xb4   box: \xe2\x94\x8c\xe2\x94\x80\xe2\x94\x90 "
            "\xe2\x94\x82 \xe2\x94\x94\xe2\x94\x80\xe2\x94\x98\r\n",
         0);
    emit(r, "Braille: \xe2\xa3\xbf\xe2\xa1\xbf\xe2\xa0\xbf  shades: \xe2\x96\x91\xe2\x96\x92\xe2\x96\x93\xe2\x96\x88\r\n",
         0);
    emit(r,
         "Link: \x1b]8;;https://github.com/StraylightRunMOO/ESCapade\x1b\\ESCapade\x1b]8;;\x1b\\\r\n",
         0);
    emit(r, "SGR: \x1b[1mbold\x1b[0m \x1b[3mitalic\x1b[0m \x1b[4munderline\x1b[0m "
            "\x1b[9mstrike\x1b[0m \x1b[7mreverse\x1b[0m\r\n",
         0);
    emit(r, "256: ", 0);
    {
        int i;
        for (i = 0; i < 24; ++i)
            emitf(r, "\x1b[48;5;%dm ", 196 + i % 6 + (i / 6) * 36);
    }
    sgr_reset(r);
    emit(r, "\r\n", 0);
    frame_wait(r);
}

static void scene_scroll_storm(reel *r, int nlines) {
    int i;
    emit(r, "\x1b[2J\x1b[H", 0);
    emit(r, "\x1b[1;1H\x1b[1;38;2;255;200;80mESCapade\x1b[0m  frozen header (DECSTBM)\r\n", 0);
    emit(r, "rows 1-2 stay; region 3-24 scrolls. Parser + buffer stress.\r\n", 0);
    emit(r, "\x1b[3;24r\x1b[3;1H", 0);
    for (i = 0; i < nlines; ++i) {
        int idx = 16 + (i * 7) % 216;
        emitf(r, "\x1b[38;5;%dmstorm %04d  CUP/LF/SGR  %s\x1b[0m\r\n", idx, i,
              (i & 1) ? "xxxxxxxxxxxxxxxxxxxxxxxx" : "++++++++++++++++++++++++");
    }
    emit(r, "\x1b[r", 0);
    frame_wait(r);
}

static void scene_cup_storm(reel *r, int ncells) {
    uint32_t rng = 1u;
    int i;
    emit(r, "\x1b[2J", 0);
    for (i = 0; i < ncells; ++i) {
        int row, col, idx;
        rng = rng * 1664525u + 1013904223u;
        row = (int)(rng % (uint32_t)REEL_ROWS) + 1;
        rng = rng * 1664525u + 1013904223u;
        col = (int)(rng % (uint32_t)REEL_COLS) + 1;
        rng = rng * 1664525u + 1013904223u;
        idx = 16 + (int)(rng % 216u);
        emitf(r, "\x1b[%d;%dH\x1b[48;5;%dm ", row, col, idx);
    }
    sgr_reset(r);
    frame_wait(r);
}

static void scene_end(reel *r) {
    emit(r, "\x1b[2J\x1b[H", 0);
    emitf(r, "\x1b[1;38;2;120;220;255mESCapade\x1b[0m %s  demo reel complete\r\n\r\n", esc_version());
    emit(r, "title  plasma  cube  unicode  DECSTBM  CUP storm\r\n", 0);
    emit(r, "generator is the embed; --record | gzip for a snapshot\r\n", 0);
    emit(r, "./demo_reel --play reel.ans --baud 9600\r\n", 0);
    frame_wait(r);
}

static int play_file(reel *r, const char *path) {
    FILE *f = fopen(path, "rb");
    char buf[4096];
    size_t n;
    if (!f) {
        fprintf(stderr, "demo_reel: cannot open %s\n", path);
        return 1;
    }
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        emit(r, buf, n);
    fclose(f);
    r->frames++;
    return 0;
}

static void usage(FILE *out) {
    fputs("usage: demo_reel [--live] [--fps N] [--baud N] [--record FILE] [--play FILE]\n"
          "  default is turbo (no pacing). --live implies --fps 15 if unset.\n"
          "  --record writes the generated (or played) byte stream.\n"
          "  --play FILE skips generation and feeds FILE through the parser.\n",
          out);
}

int main(int argc, char **argv) {
    reel r;
    esc_options opts;
    int i, live = 0, rc = 0;
    const char *record_path = NULL;
    const char *play_path = NULL;
    struct timespec t0, t1;
    double ms;
    char *utf8;

    memset(&r, 0, sizeof r);
    r.last_fg = r.last_bg = -1;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(stdout);
            return 0;
        }
        if (strcmp(argv[i], "--live") == 0) {
            live = 1;
            continue;
        }
        if (strcmp(argv[i], "--turbo") == 0) {
            live = 0;
            r.fps = 0;
            continue;
        }
        if (strcmp(argv[i], "--fps") == 0 && i + 1 < argc) {
            r.fps = atoi(argv[++i]);
            live = 1;
            continue;
        }
        if (strcmp(argv[i], "--baud") == 0 && i + 1 < argc) {
            r.baud = atoi(argv[++i]);
            continue;
        }
        if (strcmp(argv[i], "--record") == 0 && i + 1 < argc) {
            record_path = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--play") == 0 && i + 1 < argc) {
            play_path = argv[++i];
            continue;
        }
        fprintf(stderr, "demo_reel: unknown argument %s\n", argv[i]);
        usage(stderr);
        return 1;
    }
    if (live && r.fps <= 0)
        r.fps = 15;

    if (record_path) {
        r.record = fopen(record_path, "wb");
        if (!r.record) {
            fprintf(stderr, "demo_reel: cannot write %s\n", record_path);
            return 1;
        }
    }

    esc_options_default(&opts);
    opts.cols = REEL_COLS;
    opts.rows = REEL_ROWS;
    opts.scrollback_lines = 256;
    r.term = esc_terminal_create(&opts);
    if (!r.term) {
        fprintf(stderr, "demo_reel: esc_terminal_create failed\n");
        if (r.record)
            fclose(r.record);
        return 1;
    }

    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (play_path)
        rc = play_file(&r, play_path);
    else {
        scene_setup(&r);
        scene_title(&r);
        scene_plasma(&r, 24);
        scene_cube(&r, 32);
        scene_unicode(&r);
        scene_scroll_storm(&r, 96);
        scene_cup_storm(&r, 2500);
        scene_end(&r);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (r.pending && r.baud > 0)
        nap_ns((int64_t)((double)r.pending * 1.0e10 / (double)r.baud));

    ms = (double)(t1.tv_sec - t0.tv_sec) * 1000.0 + (double)(t1.tv_nsec - t0.tv_nsec) / 1.0e6;
    printf("demo_reel: %zu bytes, %zu frames, %.1f ms", r.bytes, r.frames, ms);
    if (ms > 0.0)
        printf(", %.2f MiB/s", (double)r.bytes / (1024.0 * 1024.0) / (ms / 1000.0));
    putchar('\n');
    if (record_path)
        printf("recorded %s\n", record_path);

    utf8 = esc_terminal_text(r.term);
    fputs("---- viewport ----\n", stdout);
    if (utf8) {
        fputs(utf8, stdout);
        if (utf8[0] && utf8[strlen(utf8) - 1] != '\n')
            putchar('\n');
        esc_string_free(utf8);
    }

    esc_terminal_destroy(r.term);
    if (r.record)
        fclose(r.record);
    return rc;
}
