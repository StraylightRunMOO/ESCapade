/*
 * test_terminal.c — public-API surface tests for esc_terminal.
 */
#include "test_framework.h"
#include "escapade/escapade.h"

#include <string.h>

ESC_TEST(terminal, options_default_sane) {
    esc_options o;
    esc_options_default(&o);
    ASSERT_EQ_INT(o.cols, 80);
    ASSERT_EQ_INT(o.rows, 24);
    ASSERT_TRUE(o.scrollback_lines >= 0);
    ASSERT_TRUE(o.font_size > 0);
}

ESC_TEST(terminal, create_with_null_opts_uses_defaults) {
    esc_terminal* t = esc_terminal_create(NULL);
    ASSERT_TRUE(t != NULL);
    ASSERT_EQ_INT(esc_terminal_cols(t), 80);
    ASSERT_EQ_INT(esc_terminal_rows(t), 24);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, create_with_custom_dims) {
    esc_options o; esc_options_default(&o);
    o.cols = 132; o.rows = 50;
    esc_terminal* t = esc_terminal_create(&o);
    ASSERT_EQ_INT(esc_terminal_cols(t), 132);
    ASSERT_EQ_INT(esc_terminal_rows(t), 50);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, resize_changes_dims) {
    esc_terminal* t = esc_terminal_create(NULL);
    esc_terminal_resize(t, 100, 30);
    ASSERT_EQ_INT(esc_terminal_cols(t), 100);
    ASSERT_EQ_INT(esc_terminal_rows(t), 30);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, move_cursor_clamps_to_bounds) {
    esc_terminal* t = esc_terminal_create(NULL);
    esc_terminal_move_cursor(t, 9999, 9999);
    int32_t r, c; esc_terminal_get_cursor(t, &r, &c);
    ASSERT_EQ_INT(r, 23);
    ASSERT_EQ_INT(c, 79);
    esc_terminal_move_cursor(t, -5, -5);
    esc_terminal_get_cursor(t, &r, &c);
    ASSERT_EQ_INT(r, 0);
    ASSERT_EQ_INT(c, 0);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, clear_resets_cursor_to_origin) {
    esc_terminal* t = esc_terminal_create(NULL);
    esc_terminal_write(t, (const uint8_t*)"Hello\nWorld", 11);
    esc_terminal_clear(t);
    int32_t r, c; esc_terminal_get_cursor(t, &r, &c);
    ASSERT_EQ_INT(r, 0);
    ASSERT_EQ_INT(c, 0);
    /* All cells should be blanked. */
    ASSERT_EQ_INT(esc_terminal_cell_at(t, 0, 0)->codepoint, (uint32_t)' ');
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, version_returns_nonempty_string) {
    const char* v = esc_version();
    ASSERT_TRUE(v != NULL);
    ASSERT_TRUE(strlen(v) > 0);
}

ESC_TEST(terminal, cell_at_returns_null_for_out_of_bounds) {
    esc_terminal* t = esc_terminal_create(NULL);
    ASSERT_TRUE(esc_terminal_cell_at(t, -1, 0) == NULL);
    ASSERT_TRUE(esc_terminal_cell_at(t, 0, -1) == NULL);
    ASSERT_TRUE(esc_terminal_cell_at(t, 9999, 0) == NULL);
    ASSERT_TRUE(esc_terminal_cell_at(t, 0, 9999) == NULL);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, write_null_data_is_safe) {
    esc_terminal* t = esc_terminal_create(NULL);
    esc_terminal_write(t, NULL, 100);
    esc_terminal_write(t, (const uint8_t*)"", 0);
    int32_t r, c; esc_terminal_get_cursor(t, &r, &c);
    ASSERT_EQ_INT(r, 0);
    ASSERT_EQ_INT(c, 0);
    esc_terminal_destroy(t);
}

typedef struct {
    char bytes[256];
    size_t length;
} term_capture;

static void term_event(const esc_event *ev, void *user) {
    term_capture *c = (term_capture *)user;
    if (ev->kind != ESC_EV_DATA || !c)
        return;
    if (c->length + ev->as.data.len >= sizeof c->bytes)
        return;
    memcpy(c->bytes + c->length, ev->as.data.bytes, ev->as.data.len);
    c->length += ev->as.data.len;
    c->bytes[c->length] = '\0';
}

ESC_TEST(terminal, version_is_rc4) {
    ASSERT_STR_EQ(esc_version(), "1.0.0-rc4");
}

ESC_TEST(terminal, send_key_emits_data) {
    esc_terminal *t = esc_terminal_create(NULL);
    term_capture cap = {{0}, 0};
    esc_terminal_set_event_cb(t, term_event, &cap);
    esc_terminal_send_key(t, "xy", 2);
    ASSERT_STR_EQ(cap.bytes, "xy");
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, send_paste_plain) {
    esc_terminal *t = esc_terminal_create(NULL);
    term_capture cap = {{0}, 0};
    esc_terminal_set_event_cb(t, term_event, &cap);
    esc_terminal_send_paste(t, "ab\x1b" "cd", 5);
    ASSERT_STR_EQ(cap.bytes, "abcd");
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, palette_set_get_reset) {
    esc_terminal *t = esc_terminal_create(NULL);
    uint32_t original = esc_terminal_get_palette_entry(t, 1);
    esc_terminal_set_palette_entry(t, 1, 0x112233ffu);
    ASSERT_EQ_INT(esc_terminal_get_palette_entry(t, 1), 0x112233ffu);
    esc_terminal_reset_palette_entry(t, 1);
    ASSERT_EQ_INT(esc_terminal_get_palette_entry(t, 1), original);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, color_roles_set_get_reset) {
    esc_terminal *t = esc_terminal_create(NULL);
    uint32_t original = esc_terminal_get_color(t, ESC_COLOR_FG);
    esc_terminal_set_color(t, ESC_COLOR_FG, 0xaabbccffu);
    ASSERT_EQ_INT(esc_terminal_get_color(t, ESC_COLOR_FG), 0xaabbccffu);
    esc_terminal_reset_color(t, ESC_COLOR_FG);
    ASSERT_EQ_INT(esc_terminal_get_color(t, ESC_COLOR_FG), original);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, mouse_mode_tracks_decset) {
    esc_terminal *t = esc_terminal_create(NULL);
    ASSERT_EQ_INT(esc_terminal_mouse_mode(t), 0);
    esc_terminal_write(t, (const uint8_t *)"\x1b[?1000;1006h", 13);
    int mode = esc_terminal_mouse_mode(t);
    ASSERT_TRUE((mode & (1 << 1)) != 0); /* 1000 */
    ASSERT_TRUE((mode & (1 << 4)) != 0); /* 1006 */
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, hit_test_osc8) {
    esc_terminal *t = esc_terminal_create(NULL);
    const char *link = "\x1b]8;;https://example.test\x07Hi\x1b]8;;\x07";
    esc_terminal_write(t, (const uint8_t *)link, strlen(link));
    ASSERT_STR_EQ(esc_terminal_hit_test_uri(t, 0, 0), "https://example.test");
    ASSERT_STR_EQ(esc_terminal_hit_test_uri(t, 0, 1), "https://example.test");
    ASSERT_TRUE(esc_terminal_hit_test_uri(t, 0, 2) == NULL);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, set_time_and_scroll_reset) {
    esc_options o;
    esc_options_default(&o);
    o.cols = 8;
    o.rows = 2;
    o.scrollback_lines = 16;
    esc_terminal *t = esc_terminal_create(&o);
    esc_terminal_write(t, (const uint8_t *)"a\r\nb\r\nc\r\nd\r\ne\r\nf", 16);
    ASSERT_GT(esc_terminal_scroll_max(t), 0);
    esc_terminal_scroll_to(t, 1);
    ASSERT_GT(esc_terminal_scroll_offset(t), 0);
    esc_terminal_scroll_reset(t);
    ASSERT_EQ_INT(esc_terminal_scroll_offset(t), 0);
    esc_terminal_set_time(t, 1.25f);
    esc_terminal_set_time(t, 0.0f);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, send_mouse_sgr) {
    esc_terminal *t = esc_terminal_create(NULL);
    term_capture cap = {{0}, 0};
    esc_terminal_set_event_cb(t, term_event, &cap);
    esc_terminal_write(t, (const uint8_t *)"\x1b[?1000;1006h", 13);
    esc_terminal_send_mouse(t, 0, 0, 0, true);
    ASSERT_TRUE(cap.length > 0);
    ASSERT_TRUE(cap.bytes[0] == 0x1b);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, text_dumps_utf8_and_trims_spaces) {
    esc_options o;
    esc_options_default(&o);
    o.cols = 16;
    o.rows = 3;
    o.scrollback_lines = 0;
    esc_terminal *t = esc_terminal_create(&o);
    const char *in = "Hello  \r\ne\xcc\x81 \xe7\x95\x8c";
    esc_terminal_write(t, (const uint8_t *)in, strlen(in));
    char *all = esc_terminal_text(t);
    ASSERT_TRUE(all != NULL);
    ASSERT_STR_EQ(all, "Hello\n" "e\xcc\x81 \xe7\x95\x8c\n");
    esc_string_free(all);
    char *row0 = esc_terminal_line_text(t, 0);
    ASSERT_STR_EQ(row0, "Hello");
    esc_string_free(row0);
    char *row1 = esc_terminal_line_text(t, 1);
    ASSERT_STR_EQ(row1, "e\xcc\x81 \xe7\x95\x8c");
    esc_string_free(row1);
    char *oob = esc_terminal_line_text(t, 99);
    ASSERT_STR_EQ(oob, "");
    esc_string_free(oob);
    char *nult = esc_terminal_text(NULL);
    ASSERT_STR_EQ(nult, "");
    esc_string_free(nult);
    esc_terminal_destroy(t);
}

ESC_TEST(terminal, text_follows_scroll_viewport) {
    esc_options o;
    esc_options_default(&o);
    o.cols = 8;
    o.rows = 2;
    o.scrollback_lines = 16;
    esc_terminal *t = esc_terminal_create(&o);
    esc_terminal_write(t, (const uint8_t *)"AAAA\r\nBBBB\r\nCCCC", 16);
    char *live = esc_terminal_text(t);
    ASSERT_TRUE(strstr(live, "BBBB") != NULL);
    ASSERT_TRUE(strstr(live, "CCCC") != NULL);
    ASSERT_TRUE(strstr(live, "AAAA") == NULL);
    esc_string_free(live);
    ASSERT_GT(esc_terminal_scroll_max(t), 0);
    esc_terminal_scroll_to(t, esc_terminal_scroll_max(t));
    char *hist = esc_terminal_text(t);
    ASSERT_TRUE(strstr(hist, "AAAA") != NULL);
    ASSERT_TRUE(strstr(hist, "BBBB") != NULL);
    esc_string_free(hist);
    char *top = esc_terminal_line_text(t, 0);
    ASSERT_STR_EQ(top, "AAAA");
    esc_string_free(top);
    esc_terminal_destroy(t);
}
