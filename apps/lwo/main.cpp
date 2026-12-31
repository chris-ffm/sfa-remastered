// sfa-lwo: LightWave models (assembled) as a PNG preview
//   sfa-lwo <out.png> <yaw degrees> <pitch degrees> <texture folder|-> <model.lwo> [<model.lwo> ...]
#include "formats/lwo.hpp"
#include "render/raster.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <cstdlib>

using namespace sfa;

int main(int argc, char** argv) {
    if (argc < 6) { std::fprintf(stderr, "usage: sfa-lwo <out.png> <yaw> <pitch> <texture folder|-> <model.lwo>...\n"); return 2; }
    try {
        formats::Lwo all;
        for (int i = 5; i < argc; ++i) {
            formats::Lwo m = formats::read_lwo(formats::read_file(argv[i]));
            const size_t pbase = all.points.size(), sbase = all.surface_names.size();
            all.points.insert(all.points.end(), m.points.begin(), m.points.end());
            all.surface_names.insert(all.surface_names.end(), m.surface_names.begin(), m.surface_names.end());
            all.surfaces.insert(all.surfaces.end(), m.surfaces.begin(), m.surfaces.end());
            for (auto p : m.polys) {
                for (auto& v : p.verts) v = uint16_t(v + pbase);
                if (p.surface >= 0) p.surface += int(sbase);
                all.polys.push_back(std::move(p));
            }
        }
        render::View v;
        v.yaw = float(std::atof(argv[2])) * 3.14159265f / 180;
        v.pitch = float(std::atof(argv[3])) * 3.14159265f / 180;
        std::map<std::string, formats::Indexed> cache;
        std::map<std::string, std::string> files;
        std::string texdir = argv[4];
        if (texdir != "-")
            for (const auto& e : std::filesystem::directory_iterator(texdir)) {
                std::string n = e.path().filename().string();
                for (auto& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                files[n] = e.path().string();
            }
        render::TextureLookup lookup = [&](const std::string& name) -> const formats::Indexed* {
            std::string n = name;
            for (auto& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            auto c = cache.find(n);
            if (c != cache.end()) return &c->second;
            auto f = files.find(n);
            if (f == files.end()) return nullptr;
            try { return &(cache[n] = formats::read_pcx(formats::read_file(f->second))); } catch (...) { return nullptr; }
        };
        formats::write_file(argv[1], formats::write_png(render::render_lwo(all, v, lookup)));
        std::printf("%zu points, %zu faces, %zu surfaces -> %s\n", all.points.size(), all.polys.size(), all.surfaces.size(), argv[1]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
