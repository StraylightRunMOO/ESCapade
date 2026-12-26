/*
 * Native OpenGL 3.3 sample: default fonts, ordered fallback faces, coverage
 * AA on/off, a Shadertoy-style mainImage, and UTF-8 viewport text (the same
 * dump screen readers consume).
 *
 * Linux EGL pbuffer — same context path as test/render_smoke.c. Optional PPM:
 *
 *   ./gl_terminal [out.ppm]
 */
#define GL_GLEXT_PROTOTYPES
#include "escapade/escapade.h"
#include "escapade/escapade_font.h"
#include "escapade/escapade_renderer.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ESC_SOURCE_DIR
#define ESC_SOURCE_DIR "."
#endif

static const char *kIdentity =
    "void mainImage(out vec4 c, in vec2 p) {\n"
    "    c = texture(iChannel0, p / iResolution.xy);\n"
    "}\n";

static const char *kTint =
    "void mainImage(out vec4 c, in vec2 p) {\n"
    "    vec2 uv = p / iResolution.xy;\n"
    "    vec4 t = texture(iChannel0, uv);\n"
    "    c = vec4(t.rgb * vec3(1.0, 0.92, 0.78), t.a);\n"
    "}\n";

static void *load_gl(const char *name) {
    union {
        __eglMustCastToProperFunctionPointerType f;
        void *p;
    } cast;
    cast.f = eglGetProcAddress(name);
    return cast.p;
}

static int add_fixture(esc_font_set *fonts, const char *name) {
    char path[1024];
    snprintf(path, sizeof path, "%s/test/fonts/%s", ESC_SOURCE_DIR, name);
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    long len = ftell(f);
    rewind(f);
    uint8_t *bytes = len > 0 ? (uint8_t *)malloc((size_t)len) : NULL;
    int ok = bytes && fread(bytes, 1, (size_t)len, f) == (size_t)len &&
             esc_font_set_add(fonts, bytes, (size_t)len, ESC_FONT_REGULAR);
    free(bytes);
    fclose(f);
    return ok;
}

static void print_text(const char *label, esc_terminal *t) {
    char *utf8 = esc_terminal_text(t);
    printf("---- %s ----\n%s\n", label, utf8 ? utf8 : "(null)");
    esc_string_free(utf8);
}

static int write_ppm(const char *path, int width, int height) {
    size_t row = (size_t)width * 3;
    uint8_t *pixels = (uint8_t *)malloc(row * (size_t)height);
    FILE *f;
    int y;
    if (!pixels)
        return 1;
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
    f = fopen(path, "wb");
    if (!f) {
        free(pixels);
        return 1;
    }
    fprintf(f, "P6\n%d %d\n255\n", width, height);
    for (y = height - 1; y >= 0; --y)
        fwrite(pixels + (size_t)y * row, 1, row, f);
    fclose(f);
    free(pixels);
    return 0;
}

int main(int argc, char **argv) {
    const int fb_w = 720, fb_h = 240;
    PFNEGLGETPLATFORMDISPLAYEXTPROC get_display =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay d = get_display
                       ? get_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL)
                       : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig cfg;
    EGLint count;
    EGLint attrs[] = {EGL_SURFACE_TYPE,
                      EGL_PBUFFER_BIT,
                      EGL_RENDERABLE_TYPE,
                      EGL_OPENGL_BIT,
                      EGL_RED_SIZE,
                      8,
                      EGL_GREEN_SIZE,
                      8,
                      EGL_BLUE_SIZE,
                      8,
                      EGL_NONE};
    EGLint pb[] = {EGL_WIDTH, fb_w, EGL_HEIGHT, fb_h, EGL_NONE};
    EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION,
                   3,
                   EGL_CONTEXT_MINOR_VERSION,
                   3,
                   EGL_CONTEXT_OPENGL_PROFILE_MASK,
                   EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                   EGL_NONE};
    EGLSurface surface;
    EGLContext context;
    esc_options opts;
    esc_terminal *t;
    esc_font_set *fonts;
    esc_renderer *renderer;
    esc_renderer_opts ro;
    const char *sample;

    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) {
        fprintf(stderr, "gl_terminal: no EGL display (need a GL driver)\n");
        return 77;
    }
    eglBindAPI(EGL_OPENGL_API);
    if (!eglChooseConfig(d, attrs, &cfg, 1, &count) || !count) {
        fprintf(stderr, "gl_terminal: eglChooseConfig failed\n");
        return 77;
    }
    surface = eglCreatePbufferSurface(d, cfg, pb);
    context = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ca);
    if (context == EGL_NO_CONTEXT || !eglMakeCurrent(d, surface, surface, context)) {
        fprintf(stderr, "gl_terminal: cannot create GL 3.3 context\n");
        return 77;
    }

    esc_options_default(&opts);
    opts.cols = 48;
    opts.rows = 8;
    opts.scrollback_lines = 0;
    t = esc_terminal_create(&opts);
    fonts = esc_font_set_default(18, 1);
    if (!t || !fonts) {
        fprintf(stderr, "gl_terminal: terminal/font create failed\n");
        return 1;
    }
    /* Ordered fallback: bundled ObelMono, then Arabic, then CJK fixtures. */
    if (!add_fixture(fonts, "ArabicFixture.ttf") || !add_fixture(fonts, "CJKFixture.otf")) {
        fprintf(stderr, "gl_terminal: missing test/fonts fixtures\n");
        return 1;
    }
    esc_terminal_set_fonts(t, fonts);

    renderer = esc_renderer_gl_create();
    memset(&ro, 0, sizeof ro);
    ro.framebuffer_width = fb_w;
    ro.framebuffer_height = fb_h;
    ro.fonts = fonts;
    ro.antialias = true;
    ro.use_linear_blending = true;
    ro.use_linear_correction = true;
    ro.gl_loader = load_gl;
    esc_font_set_metrics(fonts, &ro.cell_width_px, &ro.cell_height_px, NULL);
    if (!renderer || !renderer->vt->init(renderer->self, &ro)) {
        fprintf(stderr, "gl_terminal: renderer init failed\n");
        return 1;
    }
    esc_terminal_attach_renderer(t, renderer);

    sample = "\x1b[?25l"
             "\x1b[1mESCapade\x1b[0m fonts + AA + shaders\r\n"
             "Bold \x1b[1mAa\x1b[0m  Italic \x1b[3mAa\x1b[0m  "
             "BoldItalic \x1b[1;3mAa\x1b[0m\r\n"
             "Combining e\xcc\x81  Arabic \xd8\xb3\xd9\x84\xd8\xa7\xd9\x85  "
             "CJK \xe7\x95\x8c\r\n"
             "\x1b[31mred\x1b[0m \x1b[32mgreen\x1b[0m \x1b[34mblue\x1b[0m\r\n";
    esc_terminal_write(t, (const uint8_t *)sample, strlen(sample));
    esc_terminal_render(t);
    print_text("viewport UTF-8 (AA on, default pass)", t);

    if (!esc_terminal_set_custom_shader(t, kIdentity)) {
        fprintf(stderr, "gl_terminal: identity mainImage rejected\n");
        return 1;
    }
    esc_terminal_set_time(t, 0);
    esc_terminal_render(t);
    printf("identity mainImage: ok (samples iChannel0)\n");

    if (!esc_terminal_set_custom_shader(t, kTint)) {
        fprintf(stderr, "gl_terminal: tint mainImage rejected\n");
        return 1;
    }
    esc_terminal_render(t);
    printf("tint mainImage: ok\n");

    /* Coverage thresholding: antialias is frozen at init(), so recycle. */
    esc_terminal_attach_renderer(t, NULL);
    renderer->vt->shutdown(renderer->self);
    ro.antialias = false;
    if (!renderer->vt->init(renderer->self, &ro)) {
        fprintf(stderr, "gl_terminal: aliased init failed\n");
        return 1;
    }
    esc_terminal_attach_renderer(t, renderer);
    esc_terminal_set_custom_shader(t, NULL);
    esc_terminal_render(t);
    printf("antialias=false: coverage thresholded (no MSAA)\n");
    print_text("viewport UTF-8 (AA off)", t);

    if (argc > 1 && write_ppm(argv[1], fb_w, fb_h) != 0) {
        fprintf(stderr, "gl_terminal: failed to write %s\n", argv[1]);
        return 1;
    }
    if (argc > 1)
        printf("wrote %s\n", argv[1]);

    esc_terminal_attach_renderer(t, NULL);
    esc_renderer_gl_destroy(renderer);
    esc_terminal_destroy(t);
    esc_font_set_destroy(fonts);
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(d, context);
    eglDestroySurface(d, surface);
    eglTerminate(d);
    return 0;
}
