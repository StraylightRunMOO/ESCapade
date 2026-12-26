/*
 * C++17 RAII facade example. Build with -fno-exceptions -fno-rtti.
 *
 *   ./cpp_terminal
 */
#include "escapade/escapade.hpp"

#include <cstdio>
#include <string>

int main() {
    escapade::Options opts;
    opts.cols = 40;
    opts.rows = 6;
    escapade::Terminal term(opts);
    if (!term.valid()) {
        std::fprintf(stderr, "Terminal create failed\n");
        return 1;
    }

    int events = 0;
    term.on_event([&](const esc_event &ev) {
        if (ev.kind == ESC_EV_TITLE || ev.kind == ESC_EV_DATA)
            ++events;
    });
    term.write("\x1b]2;example\x07");
    term.write("\x1b[1mC++ facade\x1b[0m\r\n");
    term.write("palette and selection via RAII wrappers.\r\n");
    term.set_palette_entry(1, 0xff0000ffu);
    term.selection_begin(0, 0);
    term.selection_extend(0, 10);
    std::string selected = term.selection_text();
    std::printf("escapade %s — %dx%d events=%d selected=%s\n", escapade::Terminal::version(),
                term.cols(), term.rows(), events, selected.c_str());
    std::printf("%s\n", term.text().c_str());
    return 0;
}
