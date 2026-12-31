// sfa-text: text sample with a font (sfa-text <out.png> <font.fon|font.aaf> <palette.pal> <text>)
#include "formats/font.hpp"
#include "render/text.hpp"

#include <cstdio>
#include <string>

using namespace sfa;

int main(int argc, char** argv) {
    if (argc < 5) { std::fprintf(stderr, "usage: sfa-text <out.png> <font.fon|font.aaf> <palette.pal> <text>\n"); return 2; }
    try {
        formats::GamePalette pal = formats::read_pal(formats::read_file(argv[3]));
        formats::Indexed img;
        img.width = 560; img.height = 40;
        img.pixels.assign(size_t(img.width) * size_t(img.height), 0);
        img.palette = pal.palette; img.has_palette = true;
        std::string f = argv[2];
        auto bytes = formats::read_file(f);
        if (f.size() > 3 && (f.substr(f.size() - 3) == "AAF" || f.substr(f.size() - 3) == "aaf"))
            render::draw_aaf(img, formats::read_aaf(bytes), pal, 8, 10, argv[4], {255, 200, 90});
        else
            render::draw_fon(img, formats::read_fon(bytes), 8, 10, argv[4], 255);
        formats::write_file(argv[1], formats::write_png(formats::to_rgba(img)));
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
