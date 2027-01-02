/*
 * graphics.c — Kitty graphics, iTerm2 inline files, and sixel.
 *
 * Direct payloads only. PNG needs zlib (ESC_HAVE_ZLIB); RGB/RGBA and sixel
 * always work. Allocations are malloc because this is not a parser hot path.
 */
#define ESC_BUILDING 1

#include "graphics.h"

#ifdef ESC_HAVE_FONTS
#include "escapade/escapade_font.h"
#endif
#ifdef ESC_HAVE_ZLIB
#include <zlib.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ESC_IMAGE_MAX 64
#define ESC_PLACE_MAX 128
#define ESC_IMAGE_DIM_MAX 4096
#define ESC_IMAGE_BYTES_MAX (8u * 1024u * 1024u)
#define ESC_CELL_W_FALLBACK 8
#define ESC_CELL_H_FALLBACK 16

typedef struct {
    uint32_t id;
    uint32_t generation;
    int32_t w, h;
    uint8_t *rgba;
} esc_image;

typedef struct {
    bool used;
    uint32_t image_id;
    uint32_t placement_id;
    int32_t row, col, cols, rows;
    int32_t z_index;
    int32_t pixel_x, pixel_y;
} esc_place;

typedef struct {
    uint8_t *bytes;
    size_t len;
    size_t cap;
    uint32_t id;
    int format;
    int width, height;
    int more;
    char action;
    int quiet;
    int columns, rows;
    int pixel_x, pixel_y;
    int z_index;
    int cursor_hold;
    uint32_t placement_id;
    char transmit;
    char compression;
    char delete_spec;
} esc_kitty_job;

struct esc_graphics {
    esc_image images[ESC_IMAGE_MAX];
    esc_place places[ESC_PLACE_MAX];
    uint32_t next_image_id;
    uint32_t next_place_id;
    esc_kitty_job job;
};
typedef struct esc_graphics esc_graphics;

/* ---- helpers ----------------------------------------------------------- */

static int esc_b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return 26 + (c - 'a');
    if (c >= '0' && c <= '9')
        return 52 + (c - '0');
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

static bool esc_base64_decode(const char *in, size_t in_len, uint8_t **out, size_t *out_len) {
    size_t cap = (in_len / 4) * 3 + 4;
    if (cap > ESC_IMAGE_BYTES_MAX)
        return false;
    uint8_t *buf = (uint8_t *)malloc(cap ? cap : 1);
    if (!buf)
        return false;
    size_t n = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < in_len; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t')
            continue;
        int v = esc_b64_val(c);
        if (v < 0) {
            free(buf);
            return false;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) {
                free(buf);
                return false;
            }
            buf[n++] = (uint8_t)((acc >> bits) & 0xFFu);
        }
    }
    /* An entirely empty decode cannot describe an image. Do not expose
     * an allocated but unwritten buffer to the pixel conversion path. */
    if (!n) {
        free(buf);
        return false;
    }
    *out = buf;
    *out_len = n;
    return true;
}

static uint32_t esc_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint8_t esc_paeth(uint8_t a, uint8_t b, uint8_t c) {
    int p = (int)a + (int)b - (int)c;
    int pa = abs(p - (int)a);
    int pb = abs(p - (int)b);
    int pc = abs(p - (int)c);
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

#ifdef ESC_HAVE_ZLIB
static bool esc_inflate(const uint8_t *src, size_t src_len, uint8_t **out, size_t *out_len,
                        size_t hint) {
    if (!src || src_len == 0 || hint == 0 || hint > ESC_IMAGE_BYTES_MAX)
        return false;
    size_t cap = hint;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf)
        return false;
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    zs.next_in = (Bytef *)src;
    zs.avail_in = (uInt)src_len;
    if (inflateInit(&zs) != Z_OK) {
        free(buf);
        return false;
    }
    size_t used = 0;
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        if (used >= cap) {
            size_t ncap = cap * 2;
            if (ncap > ESC_IMAGE_BYTES_MAX || ncap <= cap) {
                inflateEnd(&zs);
                free(buf);
                return false;
            }
            uint8_t *nbuf = (uint8_t *)realloc(buf, ncap);
            if (!nbuf) {
                inflateEnd(&zs);
                free(buf);
                return false;
            }
            buf = nbuf;
            cap = ncap;
        }
        zs.next_out = buf + used;
        zs.avail_out = (uInt)(cap - used);
        rc = inflate(&zs, Z_NO_FLUSH);
        used = cap - zs.avail_out;
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&zs);
            free(buf);
            return false;
        }
    }
    inflateEnd(&zs);
    *out = buf;
    *out_len = used;
    return true;
}

static bool esc_png_decode(const uint8_t *data, size_t len, int32_t *ow, int32_t *oh,
                           uint8_t **rgba) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (len < 33 || memcmp(data, sig, 8) != 0)
        return false;
    size_t off = 8;
    int32_t w = 0, h = 0;
    int bit_depth = 0, color_type = 0, interlace = 0;
    uint8_t *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;
    bool seen_ihdr = false, seen_iend = false;
    while (off + 12 <= len && !seen_iend) {
        uint32_t clen = esc_be32(data + off);
        if ((size_t)clen > len - off - 12u) {
            free(idat);
            return false;
        }
        const uint8_t *type = data + off + 4;
        const uint8_t *chunk = data + off + 8;
        if (memcmp(type, "IHDR", 4) == 0) {
            if (clen != 13 || seen_ihdr) {
                free(idat);
                return false;
            }
            w = (int32_t)esc_be32(chunk);
            h = (int32_t)esc_be32(chunk + 4);
            bit_depth = chunk[8];
            color_type = chunk[9];
            interlace = chunk[12];
            if (chunk[10] != 0 || chunk[11] != 0 || interlace != 0 || bit_depth != 8 || w <= 0 ||
                h <= 0 || w > ESC_IMAGE_DIM_MAX || h > ESC_IMAGE_DIM_MAX) {
                free(idat);
                return false;
            }
            if (color_type != 0 && color_type != 2 && color_type != 4 && color_type != 6) {
                free(idat);
                return false;
            }
            seen_ihdr = true;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (!seen_ihdr) {
                free(idat);
                return false;
            }
            if (idat_len + clen > ESC_IMAGE_BYTES_MAX) {
                free(idat);
                return false;
            }
            if (idat_len + clen > idat_cap) {
                size_t ncap = idat_cap ? idat_cap * 2 : 4096;
                while (ncap < idat_len + clen)
                    ncap *= 2;
                uint8_t *n = (uint8_t *)realloc(idat, ncap);
                if (!n) {
                    free(idat);
                    return false;
                }
                idat = n;
                idat_cap = ncap;
            }
            /* Empty IDAT chunks are legal; do not form a NULL pointer
             * or call memcpy with a NULL destination even for zero bytes. */
            if (clen) {
                memcpy(idat + idat_len, chunk, clen);
                idat_len += clen;
            }
        } else if (memcmp(type, "IEND", 4) == 0) {
            seen_iend = true;
        }
        off += 12u + clen;
    }
    if (!seen_ihdr || !seen_iend || !idat) {
        free(idat);
        return false;
    }
    int channels = color_type == 0 ? 1 : color_type == 2 ? 3 : color_type == 4 ? 2 : 4;
    size_t stride = (size_t)w * (size_t)channels;
    size_t raw_hint = ((size_t)h * (stride + 1)) + 64;
    uint8_t *raw = NULL;
    size_t raw_len = 0;
    if (!esc_inflate(idat, idat_len, &raw, &raw_len, raw_hint)) {
        free(idat);
        return false;
    }
    free(idat);
    if (raw_len < (size_t)h * (stride + 1)) {
        free(raw);
        return false;
    }
    uint8_t *out = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!out) {
        free(raw);
        return false;
    }
    uint8_t *prev = (uint8_t *)calloc(stride, 1);
    uint8_t *cur = (uint8_t *)malloc(stride);
    if (!prev || !cur) {
        free(prev);
        free(cur);
        free(raw);
        free(out);
        return false;
    }
    const uint8_t *rp = raw;
    for (int32_t y = 0; y < h; ++y) {
        uint8_t filter = *rp++;
        memcpy(cur, rp, stride);
        rp += stride;
        for (size_t x = 0; x < stride; ++x) {
            uint8_t a = x >= (size_t)channels ? cur[x - (size_t)channels] : 0;
            uint8_t b = prev[x];
            uint8_t c = x >= (size_t)channels ? prev[x - (size_t)channels] : 0;
            uint8_t v = cur[x];
            if (filter == 1)
                v = (uint8_t)(v + a);
            else if (filter == 2)
                v = (uint8_t)(v + b);
            else if (filter == 3)
                v = (uint8_t)(v + (uint8_t)(((int)a + (int)b) / 2));
            else if (filter == 4)
                v = (uint8_t)(v + esc_paeth(a, b, c));
            else if (filter != 0) {
                free(prev);
                free(cur);
                free(raw);
                free(out);
                return false;
            }
            cur[x] = v;
        }
        for (int32_t x = 0; x < w; ++x) {
            uint8_t *px = out + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            const uint8_t *s = cur + (size_t)x * (size_t)channels;
            if (color_type == 0) {
                px[0] = px[1] = px[2] = s[0];
                px[3] = 255;
            } else if (color_type == 2) {
                px[0] = s[0];
                px[1] = s[1];
                px[2] = s[2];
                px[3] = 255;
            } else if (color_type == 4) {
                px[0] = px[1] = px[2] = s[0];
                px[3] = s[1];
            } else {
                px[0] = s[0];
                px[1] = s[1];
                px[2] = s[2];
                px[3] = s[3];
            }
        }
        memcpy(prev, cur, stride);
    }
    free(prev);
    free(cur);
    free(raw);
    *ow = w;
    *oh = h;
    *rgba = out;
    return true;
}
#endif /* ESC_HAVE_ZLIB */

static bool esc_raw_to_rgba(const uint8_t *src, size_t len, int format, int32_t w, int32_t h,
                            uint8_t **rgba) {
    if (w <= 0 || h <= 0 || w > ESC_IMAGE_DIM_MAX || h > ESC_IMAGE_DIM_MAX)
        return false;
    size_t need = (size_t)w * (size_t)h * (format == 32 ? 4u : 3u);
    if (len < need)
        return false;
    uint8_t *out = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!out)
        return false;
    for (int32_t i = 0; i < w * h; ++i) {
        uint8_t *d = out + (size_t)i * 4u;
        if (format == 32) {
            memcpy(d, src + (size_t)i * 4u, 4);
        } else {
            d[0] = src[(size_t)i * 3u];
            d[1] = src[(size_t)i * 3u + 1];
            d[2] = src[(size_t)i * 3u + 2];
            d[3] = 255;
        }
    }
    *rgba = out;
    return true;
}

static void esc_cell_px(const esc_terminal *t, int32_t *cw, int32_t *ch) {
    *cw = ESC_CELL_W_FALLBACK;
    *ch = ESC_CELL_H_FALLBACK;
#ifdef ESC_HAVE_FONTS
    if (t && t->fonts) {
        float fw = 0, fh = 0;
        esc_font_set_metrics(t->fonts, &fw, &fh, NULL);
        if (fw > 0.5f)
            *cw = (int32_t)(fw + 0.5f);
        if (fh > 0.5f)
            *ch = (int32_t)(fh + 0.5f);
    }
#else
    (void)t;
#endif
}

/* ---- store ------------------------------------------------------------- */

static esc_graphics *esc_gfx(const esc_terminal *t) { return t ? t->gfx : NULL; }

static const esc_image *esc_img_find(const esc_graphics *g, uint32_t id) {
    if (!g || id == 0)
        return NULL;
    for (int i = 0; i < ESC_IMAGE_MAX; ++i)
        if (g->images[i].id == id)
            return &g->images[i];
    return NULL;
}

static void esc_img_free_slot(esc_image *im) {
    free(im->rgba);
    memset(im, 0, sizeof *im);
}

static esc_image *esc_img_slot(esc_graphics *g, uint32_t id) {
    esc_image *existing = (esc_image *)esc_img_find(g, id);
    if (existing)
        return existing;
    for (int i = 0; i < ESC_IMAGE_MAX; ++i) {
        if (g->images[i].id == 0)
            return &g->images[i];
    }
    /* Evict the oldest generation. */
    int victim = 0;
    uint32_t best = g->images[0].generation;
    for (int i = 1; i < ESC_IMAGE_MAX; ++i) {
        if (g->images[i].generation < best) {
            best = g->images[i].generation;
            victim = i;
        }
    }
    esc_img_free_slot(&g->images[victim]);
    return &g->images[victim];
}

static void esc_place_drop_image(esc_graphics *g, uint32_t image_id) {
    for (int i = 0; i < ESC_PLACE_MAX; ++i)
        if (g->places[i].used && g->places[i].image_id == image_id)
            g->places[i].used = false;
}

static esc_place *esc_place_slot(esc_graphics *g) {
    for (int i = 0; i < ESC_PLACE_MAX; ++i)
        if (!g->places[i].used)
            return &g->places[i];
    g->places[0].used = false;
    return &g->places[0];
}

static void esc_job_clear(esc_kitty_job *j) {
    free(j->bytes);
    memset(j, 0, sizeof *j);
}

static void esc_gfx_reply(esc_terminal *t, uint32_t id, const char *msg, int quiet, bool ok) {
    if (quiet >= 2 || (ok && quiet >= 1))
        return;
    char buf[96];
    int n = snprintf(buf, sizeof buf, "\x1b_Gi=%u;%s\x1b\\", id, msg);
    if (n <= 0)
        return;
    esc_event ev = {
        .kind = ESC_EV_DATA,
        .as.data = {.bytes = (const uint8_t *)buf, .len = (size_t)n},
    };
    esc_terminal_emit(t, &ev);
}

static uint32_t esc_img_alloc_id(esc_graphics *g) {
    uint32_t id = ++g->next_image_id;
    if (id == 0)
        id = ++g->next_image_id;
    while (esc_img_find(g, id))
        id = ++g->next_image_id;
    return id;
}

static bool esc_img_store(esc_graphics *g, uint32_t id, int32_t w, int32_t h, uint8_t *rgba) {
    esc_image *im = esc_img_slot(g, id);
    if (!im) {
        free(rgba);
        return false;
    }
    free(im->rgba);
    im->id = id;
    im->w = w;
    im->h = h;
    im->rgba = rgba;
    im->generation++;
    if (im->generation == 0)
        im->generation = 1;
    if (id > g->next_image_id)
        g->next_image_id = id;
    return true;
}

static void esc_place_add(esc_terminal *t, uint32_t image_id, uint32_t placement_id, int32_t cols,
                          int32_t rows, int32_t z, int32_t px, int32_t py, int cursor_hold) {
    esc_graphics *g = t->gfx;
    esc_place *p = esc_place_slot(g);
    int32_t start_row = t->cursor.row;
    int32_t start_col = t->cursor.col;
    p->used = true;
    p->image_id = image_id;
    p->placement_id = placement_id ? placement_id : ++g->next_place_id;
    p->row = start_row;
    p->col = start_col;
    p->cols = cols < 1 ? 1 : cols;
    p->rows = rows < 1 ? 1 : rows;
    p->z_index = z;
    p->pixel_x = px;
    p->pixel_y = py;
    if (cursor_hold)
        return;
    for (int32_t i = 1; i < p->rows; ++i) {
        if (t->cursor.row == esc_buffer_scroll_bot(t->buf)) {
            esc_buffer_scroll_up(t->buf, 1, t->default_attrs);
            esc_graphics_scroll_up(t, 1);
        } else if (t->cursor.row + 1 < esc_buffer_rows(t->buf))
            ++t->cursor.row;
    }
    int32_t grid = esc_buffer_cols(t->buf);
    int32_t c = start_col + p->cols;
    if (c >= grid) {
        c = 0;
        if (t->cursor.row == esc_buffer_scroll_bot(t->buf)) {
            esc_buffer_scroll_up(t->buf, 1, t->default_attrs);
            esc_graphics_scroll_up(t, 1);
        } else if (t->cursor.row + 1 < esc_buffer_rows(t->buf))
            ++t->cursor.row;
    }
    t->cursor.col = c;
}

static void esc_place_from_pixels(esc_terminal *t, uint32_t image_id, uint32_t placement_id,
                                  int32_t img_w, int32_t img_h, int columns, int rows, int z,
                                  int px, int py, int cursor_hold) {
    int32_t cw, ch;
    esc_cell_px(t, &cw, &ch);
    int32_t cols = columns > 0 ? columns : (img_w + cw - 1) / cw;
    int32_t rws = rows > 0 ? rows : (img_h + ch - 1) / ch;
    if (cols < 1)
        cols = 1;
    if (rws < 1)
        rws = 1;
    esc_place_add(t, image_id, placement_id, cols, rws, z, px, py, cursor_hold);
}

/* ---- Kitty ------------------------------------------------------------- */

static bool esc_parse_i32(const char *s, size_t n, int *out) {
    if (n == 0 || n > 10)
        return false;
    int v = 0;
    int sign = 1;
    size_t i = 0;
    if (s[0] == '-') {
        sign = -1;
        i = 1;
        if (i == n)
            return false;
    }
    for (; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = v * sign;
    return true;
}

static void esc_kitty_keys(esc_kitty_job *j, const char *ctrl, size_t len) {
    size_t i = 0;
    while (i < len) {
        char key = ctrl[i++];
        if (i >= len || ctrl[i] != '=') {
            while (i < len && ctrl[i] != ',')
                ++i;
            if (i < len)
                ++i;
            continue;
        }
        ++i;
        size_t vs = i;
        while (i < len && ctrl[i] != ',')
            ++i;
        const char *val = ctrl + vs;
        size_t vn = i - vs;
        int num = 0;
        bool has_num = esc_parse_i32(val, vn, &num);
        if (key == 'a' && vn == 1)
            j->action = val[0];
        else if (key == 'f' && has_num)
            j->format = num;
        else if (key == 't' && vn == 1)
            j->transmit = val[0];
        else if (key == 's' && has_num)
            j->width = num;
        else if (key == 'v' && has_num)
            j->height = num;
        else if (key == 'i' && has_num && num >= 0)
            j->id = (uint32_t)num;
        else if (key == 'p' && has_num && num >= 0)
            j->placement_id = (uint32_t)num;
        else if (key == 'c' && has_num)
            j->columns = num;
        else if (key == 'r' && has_num)
            j->rows = num;
        else if (key == 'X' && has_num)
            j->pixel_x = num;
        else if (key == 'Y' && has_num)
            j->pixel_y = num;
        else if (key == 'm' && has_num)
            j->more = num;
        else if (key == 'o' && vn == 1)
            j->compression = val[0];
        else if (key == 'q' && has_num)
            j->quiet = num;
        else if (key == 'C' && has_num)
            j->cursor_hold = num;
        else if (key == 'z' && has_num)
            j->z_index = num;
        else if (key == 'd' && vn >= 1)
            j->delete_spec = val[0];
        if (i < len && ctrl[i] == ',')
            ++i;
    }
}

static bool esc_job_append(esc_kitty_job *j, const uint8_t *p, size_t n) {
    if (j->len + n > ESC_IMAGE_BYTES_MAX)
        return false;
    if (j->len + n > j->cap) {
        size_t ncap = j->cap ? j->cap * 2 : 4096;
        while (ncap < j->len + n)
            ncap *= 2;
        if (ncap > ESC_IMAGE_BYTES_MAX)
            ncap = ESC_IMAGE_BYTES_MAX;
        uint8_t *nb = (uint8_t *)realloc(j->bytes, ncap);
        if (!nb)
            return false;
        j->bytes = nb;
        j->cap = ncap;
    }
    memcpy(j->bytes + j->len, p, n);
    j->len += n;
    return true;
}

static bool esc_kitty_materialize(esc_kitty_job *j, int32_t *w, int32_t *h, uint8_t **rgba) {
    uint8_t *decoded = NULL;
    size_t dlen = 0;
    if (!j->bytes || j->len == 0 ||
        !esc_base64_decode((const char *)j->bytes, j->len, &decoded, &dlen))
        return false;
    const uint8_t *src = decoded;
    size_t len = dlen;
    uint8_t *inflated = NULL;
    size_t inflated_len = 0;
    if (j->compression == 'z') {
#ifdef ESC_HAVE_ZLIB
        size_t hint = j->format == 24 ? (size_t)j->width * (size_t)j->height * 3u
                                      : (size_t)j->width * (size_t)j->height * 4u;
        if (hint == 0)
            hint = len * 2 + 64;
        if (!esc_inflate(src, len, &inflated, &inflated_len, hint + 64)) {
            free(decoded);
            return false;
        }
        src = inflated;
        len = inflated_len;
#else
        free(decoded);
        return false;
#endif
    }
    bool ok = false;
    if (j->format == 100 || j->format == 0) {
#ifdef ESC_HAVE_ZLIB
        ok = esc_png_decode(src, len, w, h, rgba);
#endif
    } else if (j->format == 24 || j->format == 32) {
        ok = esc_raw_to_rgba(src, len, j->format, j->width, j->height, rgba);
        if (ok) {
            *w = j->width;
            *h = j->height;
        }
    }
    free(decoded);
    free(inflated);
    return ok;
}

static void esc_kitty_delete(esc_terminal *t, esc_kitty_job *j) {
    esc_graphics *g = t->gfx;
    char spec = j->delete_spec ? j->delete_spec : 'a';
    if (spec == 'a' || spec == 'A') {
        for (int i = 0; i < ESC_IMAGE_MAX; ++i)
            esc_img_free_slot(&g->images[i]);
        memset(g->places, 0, sizeof g->places);
        return;
    }
    if (spec == 'i' || spec == 'I') {
        esc_image *im = (esc_image *)esc_img_find(g, j->id);
        if (im)
            esc_img_free_slot(im);
        esc_place_drop_image(g, j->id);
        return;
    }
    if (spec == 'p' || spec == 'P') {
        for (int i = 0; i < ESC_PLACE_MAX; ++i) {
            if (g->places[i].used && g->places[i].image_id == j->id &&
                (j->placement_id == 0 || g->places[i].placement_id == j->placement_id))
                g->places[i].used = false;
        }
        return;
    }
    if (spec == 'c' || spec == 'C') {
        for (int i = 0; i < ESC_PLACE_MAX; ++i) {
            esc_place *p = &g->places[i];
            if (!p->used)
                continue;
            if (t->cursor.row >= p->row && t->cursor.row < p->row + p->rows &&
                t->cursor.col >= p->col && t->cursor.col < p->col + p->cols)
                p->used = false;
        }
    }
}

void esc_graphics_apc(esc_terminal *t, const char *data, size_t len) {
    if (!t || !t->gfx || !data || len == 0)
        return;
    esc_graphics *g = t->gfx;
    size_t sep = 0;
    while (sep < len && data[sep] != ';')
        ++sep;
    esc_kitty_job *j = &g->job;
    if (j->more == 0)
        esc_job_clear(j);
    esc_kitty_keys(j, data, sep);
    const char *payload = (sep < len) ? data + sep + 1 : data + len;
    size_t plen = (sep < len) ? len - sep - 1 : 0;

    if (j->action == 0)
        j->action = 't';
    if (j->transmit == 0)
        j->transmit = 'd';

    if (j->action == 'd') {
        esc_kitty_delete(t, j);
        esc_job_clear(j);
        return;
    }
    if (j->action == 'q') {
        uint32_t id = j->id;
        bool ok = esc_img_find(g, id) != NULL;
        esc_gfx_reply(t, id, ok ? "OK" : "ENOENT", j->quiet, ok);
        esc_job_clear(j);
        return;
    }
    if (j->action == 'p') {
        const esc_image *im = esc_img_find(g, j->id);
        if (!im) {
            esc_gfx_reply(t, j->id, "ENOENT", j->quiet, false);
            esc_job_clear(j);
            return;
        }
        esc_place_from_pixels(t, im->id, j->placement_id, im->w, im->h, j->columns, j->rows,
                              j->z_index, j->pixel_x, j->pixel_y, j->cursor_hold);
        esc_gfx_reply(t, im->id, "OK", j->quiet, true);
        esc_job_clear(j);
        return;
    }
    if (j->action != 't' && j->action != 'T') {
        esc_job_clear(j);
        return;
    }
    if (j->transmit != 'd') {
        esc_gfx_reply(t, j->id, "EINVAL", j->quiet, false);
        esc_job_clear(j);
        return;
    }
    if (plen && !esc_job_append(j, (const uint8_t *)payload, plen)) {
        esc_gfx_reply(t, j->id, "EINVAL", j->quiet, false);
        esc_job_clear(j);
        return;
    }
    if (j->more) {
        j->more = 1;
        return;
    }
    if (j->id == 0)
        j->id = esc_img_alloc_id(g);
    int32_t w = 0, h = 0;
    uint8_t *rgba = NULL;
    if (!esc_kitty_materialize(j, &w, &h, &rgba)) {
        esc_gfx_reply(t, j->id, "EINVAL", j->quiet, false);
        esc_job_clear(j);
        return;
    }
    if (!esc_img_store(g, j->id, w, h, rgba)) {
        esc_gfx_reply(t, j->id, "EINVAL", j->quiet, false);
        esc_job_clear(j);
        return;
    }
    if (j->action == 'T')
        esc_place_from_pixels(t, j->id, j->placement_id, w, h, j->columns, j->rows, j->z_index,
                              j->pixel_x, j->pixel_y, j->cursor_hold);
    esc_gfx_reply(t, j->id, "OK", j->quiet, true);
    esc_job_clear(j);
}

/* ---- sixel ------------------------------------------------------------- */

static int esc_sixel_read_int(const char *d, size_t n, size_t *i) {
    int v = 0;
    while (*i < n && d[*i] >= '0' && d[*i] <= '9') {
        if (v < 100000)
            v = v * 10 + (d[*i] - '0');
        ++(*i);
    }
    return v;
}

static void esc_sixel_extent(const char *d, size_t n, int *ow, int *oh, int *ph, int *pv) {
    int x = 0, y = 0, maxw = 0, maxh = 6, rep = 1;
    *ph = *pv = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)d[i++];
        if (c == '"') {
            (void)esc_sixel_read_int(d, n, &i);
            if (i < n && d[i] == ';')
                ++i;
            (void)esc_sixel_read_int(d, n, &i);
            if (i < n && d[i] == ';')
                ++i;
            *ph = esc_sixel_read_int(d, n, &i);
            if (i < n && d[i] == ';')
                ++i;
            *pv = esc_sixel_read_int(d, n, &i);
        } else if (c == '#') {
            (void)esc_sixel_read_int(d, n, &i);
            if (i < n && d[i] == ';') {
                ++i;
                (void)esc_sixel_read_int(d, n, &i);
                while (i < n && d[i] == ';') {
                    ++i;
                    (void)esc_sixel_read_int(d, n, &i);
                }
            }
        } else if (c == '!') {
            rep = esc_sixel_read_int(d, n, &i);
            if (rep < 1)
                rep = 1;
        } else if (c == '$') {
            x = 0;
            rep = 1;
        } else if (c == '-') {
            x = 0;
            y += 6;
            if (y + 6 > maxh)
                maxh = y + 6;
            rep = 1;
        } else if (c >= '?' && c <= '~') {
            x += rep;
            if (x > maxw)
                maxw = x;
            if (y + 6 > maxh)
                maxh = y + 6;
            rep = 1;
        } else {
            rep = 1;
        }
    }
    if (*ph > maxw)
        maxw = *ph;
    if (*pv > maxh)
        maxh = *pv;
    *ow = maxw;
    *oh = maxh;
}

void esc_graphics_sixel(esc_terminal *t, const int32_t *params, int32_t nparams, const char *data,
                        size_t len) {
    if (!t || !t->gfx || !data || len == 0)
        return;
    int p2 = (nparams >= 2) ? params[1] : 0;
    int w = 0, h = 0, ph = 0, pv = 0;
    esc_sixel_extent(data, len, &w, &h, &ph, &pv);
    if (w <= 0 || h <= 0 || w > ESC_IMAGE_DIM_MAX || h > ESC_IMAGE_DIM_MAX)
        return;
    size_t bytes = (size_t)w * (size_t)h * 4u;
    if (bytes > ESC_IMAGE_BYTES_MAX)
        return;
    uint8_t *rgba = (uint8_t *)calloc(bytes, 1);
    if (!rgba)
        return;
    uint32_t pal[256];
    for (int i = 0; i < 256; ++i)
        pal[i] = 0x000000FFu;
    pal[0] = 0x000000FFu;
    pal[1] = 0xFF0000FFu;
    pal[2] = 0x00FF00FFu;
    pal[3] = 0xFFFF00FFu;
    pal[4] = 0x0000FFFFu;
    pal[5] = 0xFF00FFFFu;
    pal[6] = 0x00FFFFFFu;
    pal[7] = 0xFFFFFFFFu;
    int x = 0, y = 0, color = 0, rep = 1;
    for (size_t i = 0; i < len;) {
        unsigned char c = (unsigned char)data[i++];
        if (c == '"') {
            (void)esc_sixel_read_int(data, len, &i);
            if (i < len && data[i] == ';')
                ++i;
            (void)esc_sixel_read_int(data, len, &i);
            if (i < len && data[i] == ';')
                ++i;
            (void)esc_sixel_read_int(data, len, &i);
            if (i < len && data[i] == ';')
                ++i;
            (void)esc_sixel_read_int(data, len, &i);
        } else if (c == '#') {
            int pc = esc_sixel_read_int(data, len, &i);
            if (pc < 0)
                pc = 0;
            if (pc > 255)
                pc = 255;
            if (i < len && data[i] == ';') {
                ++i;
                int pu = esc_sixel_read_int(data, len, &i);
                int px = 0, py = 0, pz = 0;
                if (i < len && data[i] == ';') {
                    ++i;
                    px = esc_sixel_read_int(data, len, &i);
                }
                if (i < len && data[i] == ';') {
                    ++i;
                    py = esc_sixel_read_int(data, len, &i);
                }
                if (i < len && data[i] == ';') {
                    ++i;
                    pz = esc_sixel_read_int(data, len, &i);
                }
                if (pu == 2) {
                    uint32_t r = (uint32_t)(px * 255 / 100);
                    uint32_t gv = (uint32_t)(py * 255 / 100);
                    uint32_t b = (uint32_t)(pz * 255 / 100);
                    pal[pc] = (r << 24) | (gv << 16) | (b << 8) | 0xFFu;
                }
            }
            color = pc;
        } else if (c == '!') {
            rep = esc_sixel_read_int(data, len, &i);
            if (rep < 1)
                rep = 1;
        } else if (c == '$') {
            x = 0;
            rep = 1;
        } else if (c == '-') {
            x = 0;
            y += 6;
            rep = 1;
        } else if (c >= '?' && c <= '~') {
            int bits = c - 63;
            uint32_t rgba32 = pal[color & 255];
            uint8_t cr = (uint8_t)(rgba32 >> 24), cg = (uint8_t)(rgba32 >> 16),
                         cb = (uint8_t)(rgba32 >> 8);
            for (int k = 0; k < rep; ++k) {
                if (x >= w)
                    break;
                for (int b = 0; b < 6; ++b) {
                    int yy = y + b;
                    if (yy < 0 || yy >= h)
                        continue;
                    if (bits & (1 << b)) {
                        uint8_t *px = rgba + ((size_t)yy * (size_t)w + (size_t)x) * 4u;
                        px[0] = cr;
                        px[1] = cg;
                        px[2] = cb;
                        px[3] = 255;
                    } else if (p2 != 1) {
                        uint8_t *px = rgba + ((size_t)yy * (size_t)w + (size_t)x) * 4u;
                        if (px[3] == 0) {
                            uint32_t bg = pal[0];
                            px[0] = (uint8_t)(bg >> 24);
                            px[1] = (uint8_t)(bg >> 16);
                            px[2] = (uint8_t)(bg >> 8);
                            px[3] = 255;
                        }
                    }
                }
                ++x;
            }
            rep = 1;
        } else {
            rep = 1;
        }
    }
    esc_graphics *g = t->gfx;
    uint32_t id = esc_img_alloc_id(g);
    if (!esc_img_store(g, id, w, h, rgba))
        return;
    esc_place_from_pixels(t, id, 0, w, h, 0, 0, 0, 0, 0, 0);
}

/* ---- iTerm2 OSC 1337 --------------------------------------------------- */

static bool esc_kv_find(const char *s, size_t n, const char *key, const char **val, size_t *vlen) {
    size_t klen = strlen(key);
    size_t i = 0;
    while (i < n) {
        size_t start = i;
        while (i < n && s[i] != ';' && s[i] != ':')
            ++i;
        size_t tok_n = i - start;
        if (tok_n >= klen + 1 && memcmp(s + start, key, klen) == 0 && s[start + klen] == '=') {
            *val = s + start + klen + 1;
            *vlen = tok_n - klen - 1;
            return true;
        }
        if (i < n && (s[i] == ';' || s[i] == ':'))
            ++i;
        if (i > start && s[start] == ':')
            break;
    }
    return false;
}

void esc_graphics_iterm(esc_terminal *t, const char *body, size_t len) {
    if (!t || !t->gfx || !body || len < 5)
        return;
    if (len < 5 || memcmp(body, "File=", 5) != 0)
        return;
    const char *keys = body + 5;
    size_t kn = len - 5;
    size_t colon = 0;
    while (colon < kn && keys[colon] != ':')
        ++colon;
    if (colon >= kn)
        return;
    const char *v;
    size_t vn;
    int inline_flag = 0;
    if (esc_kv_find(keys, colon, "inline", &v, &vn)) {
        int n = 0;
        if (esc_parse_i32(v, vn, &n))
            inline_flag = n;
    }
    if (!inline_flag)
        return;
    uint8_t *decoded = NULL;
    size_t dlen = 0;
    if (!esc_base64_decode(keys + colon + 1, kn - colon - 1, &decoded, &dlen))
        return;
    int32_t w = 0, h = 0;
    uint8_t *rgba = NULL;
#ifdef ESC_HAVE_ZLIB
    if (!esc_png_decode(decoded, dlen, &w, &h, &rgba)) {
        free(decoded);
        return;
    }
#else
    free(decoded);
    return;
#endif
    free(decoded);
    int columns = 0, rows = 0;
    if (esc_kv_find(keys, colon, "width", &v, &vn)) {
        int n = 0;
        if (esc_parse_i32(v, vn, &n))
            columns = n;
    }
    if (esc_kv_find(keys, colon, "height", &v, &vn)) {
        int n = 0;
        if (esc_parse_i32(v, vn, &n))
            rows = n;
    }
    esc_graphics *g = t->gfx;
    uint32_t id = esc_img_alloc_id(g);
    if (!esc_img_store(g, id, w, h, rgba))
        return;
    esc_place_from_pixels(t, id, 0, w, h, columns, rows, 0, 0, 0, 0);
}

/* ---- lifecycle / query ------------------------------------------------- */

void esc_graphics_init(esc_terminal *t) {
    if (!t)
        return;
    t->gfx = (esc_graphics *)calloc(1, sizeof(esc_graphics));
}

void esc_graphics_free(esc_terminal *t) {
    if (!t || !t->gfx)
        return;
    esc_graphics_reset(t);
    free(t->gfx);
    t->gfx = NULL;
}

void esc_graphics_reset(esc_terminal *t) {
    esc_graphics *g = esc_gfx(t);
    if (!g)
        return;
    for (int i = 0; i < ESC_IMAGE_MAX; ++i)
        esc_img_free_slot(&g->images[i]);
    memset(g->places, 0, sizeof g->places);
    esc_job_clear(&g->job);
    g->next_image_id = 0;
    g->next_place_id = 0;
}

void esc_graphics_scroll_up(esc_terminal *t, int32_t count) {
    esc_graphics *g = esc_gfx(t);
    if (!g || count <= 0)
        return;
    for (int i = 0; i < ESC_PLACE_MAX; ++i) {
        if (!g->places[i].used)
            continue;
        g->places[i].row -= count;
        if (g->places[i].row + g->places[i].rows <= 0)
            g->places[i].used = false;
    }
}

size_t esc_graphics_count(const esc_terminal *t) {
    const esc_graphics *g = esc_gfx(t);
    if (!g)
        return 0;
    size_t n = 0;
    for (int i = 0; i < ESC_PLACE_MAX; ++i)
        if (g->places[i].used && esc_img_find(g, g->places[i].image_id))
            ++n;
    return n;
}

static bool esc_place_to_span(const esc_graphics *g, const esc_place *p, esc_image_span *out) {
    const esc_image *im = esc_img_find(g, p->image_id);
    if (!im || !im->rgba)
        return false;
    out->image_id = p->image_id;
    out->placement_id = p->placement_id;
    out->generation = im->generation;
    out->row = p->row;
    out->col = p->col;
    out->cols = p->cols;
    out->rows = p->rows;
    out->z_index = p->z_index;
    out->pixel_x = p->pixel_x;
    out->pixel_y = p->pixel_y;
    out->img_w = im->w;
    out->img_h = im->h;
    out->rgba = im->rgba;
    return true;
}

bool esc_graphics_at(const esc_terminal *t, size_t index, esc_image_span *out) {
    const esc_graphics *g = esc_gfx(t);
    if (!g || !out)
        return false;
    size_t n = 0;
    for (int i = 0; i < ESC_PLACE_MAX; ++i) {
        if (!g->places[i].used)
            continue;
        if (n == index)
            return esc_place_to_span(g, &g->places[i], out);
        ++n;
    }
    return false;
}

void esc_graphics_fill_spans(const esc_terminal *t, esc_image_span *out, size_t cap, size_t *n) {
    const esc_graphics *g = esc_gfx(t);
    size_t count = 0;
    if (!g || !out) {
        if (n)
            *n = 0;
        return;
    }
    /* Insertion sort by z_index so the renderer can draw back-to-front. */
    esc_image_span tmp[ESC_PLACE_MAX];
    for (int i = 0; i < ESC_PLACE_MAX; ++i) {
        if (!g->places[i].used)
            continue;
        if (!esc_place_to_span(g, &g->places[i], &tmp[count]))
            continue;
        size_t j = count;
        while (j > 0 && tmp[j - 1].z_index > tmp[j].z_index) {
            esc_image_span s = tmp[j - 1];
            tmp[j - 1] = tmp[j];
            tmp[j] = s;
            --j;
        }
        ++count;
    }
    if (count > cap)
        count = cap;
    memcpy(out, tmp, count * sizeof(esc_image_span));
    if (n)
        *n = count;
}

size_t esc_terminal_image_count(const esc_terminal *t) { return esc_graphics_count(t); }

bool esc_terminal_image_at(const esc_terminal *t, size_t index, esc_image_span *out) {
    return esc_graphics_at(t, index, out);
}
