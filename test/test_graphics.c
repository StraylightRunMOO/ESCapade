/*
 * test_graphics.c — Kitty APC, sixel DCS, and iTerm2 OSC 1337.
 */
#include "test_framework.h"
#include "escapade/escapade.h"

#include <stdio.h>
#include <string.h>

static esc_terminal *mk_term(int32_t cols, int32_t rows) {
    esc_options o;
    esc_options_default(&o);
    o.cols = cols;
    o.rows = rows;
    o.scrollback_lines = 20;
    return esc_terminal_create(&o);
}

static void feed(esc_terminal *t, const char *s) {
    esc_terminal_write(t, (const uint8_t *)s, strlen(s));
}

static char g_reply[128];
static size_t g_reply_len;

static void on_data(const esc_event *ev, void *user) {
    (void)user;
    if (ev->kind != ESC_EV_DATA || !ev->as.data.bytes)
        return;
    size_t n = ev->as.data.len;
    if (n >= sizeof g_reply)
        n = sizeof g_reply - 1;
    memcpy(g_reply, ev->as.data.bytes, n);
    g_reply[n] = 0;
    g_reply_len = n;
}

ESC_TEST(graphics, kitty_rgb_direct_places) {
    esc_terminal *t = mk_term(40, 12);
    /* 1x1 red RGB, silent. /wAA is base64 of FF 00 00. */
    feed(t, "\x1b_Ga=T,f=24,s=1,v=1,i=7,q=2;/wAA\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_image_span span;
    memset(&span, 0, sizeof span);
    ASSERT_TRUE(esc_terminal_image_at(t, 0, &span));
    ASSERT_EQ_INT((int)span.image_id, 7);
    ASSERT_EQ_INT(span.img_w, 1);
    ASSERT_EQ_INT(span.img_h, 1);
    ASSERT_TRUE(span.rgba != NULL);
    ASSERT_EQ_INT(span.rgba[0], 255);
    ASSERT_EQ_INT(span.rgba[1], 0);
    ASSERT_EQ_INT(span.rgba[2], 0);
    ASSERT_EQ_INT(span.rgba[3], 255);
    ASSERT_EQ_INT(span.row, 0);
    ASSERT_EQ_INT(span.col, 0);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, kitty_chunked_then_query) {
    esc_terminal *t = mk_term(40, 12);
    memset(g_reply, 0, sizeof g_reply);
    g_reply_len = 0;
    esc_terminal_set_event_cb(t, on_data, NULL);
    feed(t, "\x1b_Ga=t,f=24,s=1,v=1,i=3,m=1,q=2;/w\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    feed(t, "\x1b_Gm=0,q=2;AA\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0); /* transmit only */
    feed(t, "\x1b_Ga=p,i=3,q=1\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    feed(t, "\x1b_Ga=q,i=3\x1b\\");
    ASSERT_TRUE(g_reply_len > 0);
    ASSERT_TRUE(strstr(g_reply, "OK") != NULL);
    feed(t, "\x1b_Ga=q,i=99\x1b\\");
    ASSERT_TRUE(strstr(g_reply, "ENOENT") != NULL);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, kitty_delete_all) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\x1b_Ga=T,f=24,s=1,v=1,i=1,q=2;/wAA\x1b\\");
    feed(t, "\x1b_Ga=T,f=24,s=1,v=1,i=2,q=2;/wAA\x1b\\");
    ASSERT_TRUE(esc_terminal_image_count(t) >= 1);
    feed(t, "\x1b_Ga=d,d=a,q=2\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, kitty_rejects_file_transmit) {
    esc_terminal *t = mk_term(40, 12);
    memset(g_reply, 0, sizeof g_reply);
    esc_terminal_set_event_cb(t, on_data, NULL);
    feed(t, "\x1b_Ga=T,f=100,t=f,i=1;/tmp/x.png\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    ASSERT_TRUE(strstr(g_reply, "EINVAL") != NULL);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, kitty_cursor_hold) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\x1b_Ga=T,f=24,s=1,v=1,i=1,C=1,q=2;/wAA\x1b\\");
    int32_t r = -1, c = -1;
    esc_terminal_get_cursor(t, &r, &c);
    ASSERT_EQ_INT(r, 0);
    ASSERT_EQ_INT(c, 0);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, sixel_red_band) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\x1bPq#1;2;100;0;0~\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_image_span span;
    memset(&span, 0, sizeof span);
    ASSERT_TRUE(esc_terminal_image_at(t, 0, &span));
    ASSERT_TRUE(span.img_w >= 1);
    ASSERT_TRUE(span.img_h >= 6);
    ASSERT_TRUE(span.rgba != NULL);
    ASSERT_EQ_INT(span.rgba[0], 255);
    ASSERT_EQ_INT(span.rgba[1], 0);
    ASSERT_EQ_INT(span.rgba[2], 0);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, reset_clears_images) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\x1b_Ga=T,f=24,s=1,v=1,i=1,q=2;/wAA\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_terminal_reset(t);
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, apc_without_g_is_ignored) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\x1b_Hello\x1b\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    esc_terminal_destroy(t);
}

#ifdef ESC_HAVE_ZLIB
/* 1x1 red PNG. */
static const uint8_t k_png_1x1[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44,
    0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00, 0x00, 0x90,
    0x77, 0x53, 0xde, 0x00, 0x00, 0x00, 0x0c, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xf8,
    0xcf, 0xc0, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0xf7, 0x03, 0x41, 0x43, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

static void b64_encode(const uint8_t *in, size_t n, char *out, size_t out_cap) {
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)in[i] << 16;
        if (i + 1 < n)
            v |= (unsigned)in[i + 1] << 8;
        if (i + 2 < n)
            v |= (unsigned)in[i + 2];
        if (o + 4 >= out_cap)
            break;
        out[o++] = tab[(v >> 18) & 63];
        out[o++] = tab[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? tab[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? tab[v & 63] : '=';
    }
    out[o] = 0;
}

ESC_TEST(graphics, kitty_png) {
    esc_terminal *t = mk_term(40, 12);
    char b64[256];
    b64_encode(k_png_1x1, sizeof k_png_1x1, b64, sizeof b64);
    char seq[512];
    snprintf(seq, sizeof seq, "\x1b_Ga=T,f=100,i=5,q=2;%s\x1b\\", b64);
    feed(t, seq);
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_image_span span;
    memset(&span, 0, sizeof span);
    ASSERT_TRUE(esc_terminal_image_at(t, 0, &span));
    ASSERT_EQ_INT(span.img_w, 1);
    ASSERT_EQ_INT(span.img_h, 1);
    ASSERT_EQ_INT(span.rgba[0], 255);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, kitty_png_empty_idat) {
    /* A zero-length IDAT preceding the existing non-empty IDAT is legal. */
    static const uint8_t empty_idat[] = {
        0, 0, 0, 0, 'I', 'D', 'A', 'T', 0x35, 0xaf, 0x06, 0x1e};
    uint8_t png[sizeof k_png_1x1 + sizeof empty_idat];
    memcpy(png, k_png_1x1, 33);
    memcpy(png + 33, empty_idat, sizeof empty_idat);
    memcpy(png + 33 + sizeof empty_idat, k_png_1x1 + 33, sizeof k_png_1x1 - 33);
    char b64[256], seq[512];
    b64_encode(png, sizeof png, b64, sizeof b64);
    snprintf(seq, sizeof seq, "\\x1b_Ga=T,f=100,i=5,q=2;%s\\x1b\\\\", b64);
    esc_terminal *t = mk_term(40, 12);
    feed(t, seq);
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_terminal_destroy(t);
}

ESC_TEST(graphics, iterm2_inline_png) {
    esc_terminal *t = mk_term(40, 12);
    char b64[256];
    b64_encode(k_png_1x1, sizeof k_png_1x1, b64, sizeof b64);
    char seq[512];
    snprintf(seq, sizeof seq, "\x1b]1337;File=inline=1;width=2:%s\x07", b64);
    feed(t, seq);
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 1);
    esc_image_span span;
    memset(&span, 0, sizeof span);
    ASSERT_TRUE(esc_terminal_image_at(t, 0, &span));
    ASSERT_EQ_INT(span.cols, 2);
    ASSERT_EQ_INT(span.img_w, 1);
    esc_terminal_destroy(t);
}
#endif

ESC_TEST(graphics, kitty_empty_decoded_payload) {
    esc_terminal *t = mk_term(40, 12);
    feed(t, "\\x1b_Ga=T,f=24,s=1,v=1,i=9,q=2;=\\x1b\\\\");
    ASSERT_EQ_INT((int)esc_terminal_image_count(t), 0);
    esc_terminal_destroy(t);
}
