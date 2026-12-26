#include "escapade/escapade.hpp"
#include <cassert>
#include <cstring>
#include <utility>
int main() {
    int calls = 0;
    escapade::Terminal moved;
    {
        escapade::Terminal original;
        original.on_event([&](const esc_event &) { ++calls; });
        moved = std::move(original);
    }
    moved.send_key("x");
    assert(calls == 1);
    escapade::Terminal constructed(std::move(moved));
    constructed.send_key("x");
    assert(calls == 2);
#ifdef ESC_HAVE_FONTS
    escapade::FontSet fonts;
    assert(fonts.valid());
    constructed.fonts(fonts);
    assert(fonts.size(16, 2));
#endif
    constructed.write("Hello");
    constructed.set_time(0.5f);
    constructed.set_palette_entry(1, 0x112233ffu);
    assert(constructed.palette_entry(1) == 0x112233ffu);
    constructed.reset_palette_entry(1);
    constructed.move_cursor(0, 0);
    int32_t row = -1, col = -1;
    constructed.cursor(&row, &col);
    assert(row == 0 && col == 0);
    assert(constructed.cell_at(0, 0) != nullptr);
    constructed.selection_begin(0, 0);
    constructed.selection_extend(0, 4);
    assert(constructed.selection_text() == "Hello");
    assert(constructed.text().find("Hello") != std::string::npos);
    assert(constructed.line_text(0) == "Hello");
    assert(constructed.image_count() == 0);
    constructed.selection_clear();
    constructed.scroll_reset();
    assert(std::strcmp(escapade::Terminal::version(), "1.0.0-rc4") == 0);
#ifdef ESC_HAVE_TELNET
    {
        escapade::TelnetOptions opts;
        assert(opts.port == 23);
        opts.host = "127.0.0.1";
        opts.port = 1;
        escapade::TelnetSession session(opts);
        assert(!session.valid());
    }
#endif
    return 0;
}
