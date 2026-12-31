#include "foreign_model.hpp"

#include "nif.hpp"
#include "tga.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <sstream>
#include <map>

namespace sfa::remaster {

namespace fs = std::filesystem;
using formats::FormatError;

namespace {

using V = std::array<float, 3>;
float dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V cross(const V& a, const V& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V norm(const V& a) { const float l = std::sqrt(dot(a, a)); return l > 0 ? V{a[0] / l, a[1] / l, a[2] / l} : a; }
V lightwave(const V& a) { return {a[0], a[2], a[1]}; }   // BC: x right, y forward, z up

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Mesh {
    std::vector<V> points, normals;   // normals empty = compute them
    std::vector<std::array<float, 2>> uv;
    std::vector<std::array<uint16_t, 3>> tris;
    std::string texture;
    V color{1, 1, 1};
};

// vertex normals over points at the same position (also across sub meshes), creases above 40° stay sharp
void add_normals(std::vector<Mesh>& meshes) {
    struct Face { V n; float area; };
    std::map<V, std::vector<Face>> at;
    auto face = [](const Mesh& m, const std::array<uint16_t, 3>& t) {
        const V c = cross(sub(m.points[t[1]], m.points[t[0]]), sub(m.points[t[2]], m.points[t[0]]));
        return Face{norm(c), std::sqrt(dot(c, c))};
    };
    for (const Mesh& m : meshes) for (const auto& t : m.tris) for (uint16_t i : t) at[m.points[i]].push_back(face(m, t));
    const float cos_max = std::cos(40.f * 3.14159265f / 180.f);
    for (Mesh& m : meshes) {
        if (m.normals.size() == m.points.size()) continue;
        Mesh r;
        r.texture = m.texture; r.color = m.color;
        std::vector<std::array<uint16_t, 3>> tris;
        for (const auto& t : m.tris) {
            const V fn = face(m, t).n;
            for (uint16_t i : t) {
                V n{};
                for (const Face& f : at[m.points[i]])
                    if (dot(f.n, fn) >= cos_max) for (size_t k = 0; k < 3; ++k) n[k] += f.n[k] * f.area;
                r.points.push_back(m.points[i]);
                r.normals.push_back(dot(n, n) > 0 ? norm(n) : fn);
                if (!m.uv.empty()) r.uv.push_back(m.uv[i]);
            }
        }
        m = std::move(r);   // without tris: the points are already triangles
    }
}

} // namespace

std::vector<ForeignSkin> read_skins(const std::string& nif_path) {
    std::vector<ForeignSkin> out;
    std::ifstream in(nif_path.substr(0, nif_path.rfind('.')) + ".skins");
    for (std::string line; std::getline(in, line);) {
        const size_t e = line.find(" = "), s = line.find('|', e == std::string::npos ? 0 : e);
        if (e != std::string::npos && s != std::string::npos) out.push_back({line.substr(0, e), line.substr(e + 3, s - e - 3), line.substr(s + 1)});
    }
    return out;
}

game::MountSet read_mounts(const std::string& nif_path) {
    game::MountSet out;
    std::ifstream in(nif_path.substr(0, nif_path.rfind('.')) + ".mounts");
    std::string head;
    if (!(in >> head) || head != "hull") return out;
    for (auto* v : {&out.lo, &out.hi}) for (double& c : *v) in >> c;
    for (game::PhaserMount m;;) {
        for (auto* v : {&m.pos, &m.fwd, &m.up}) for (double& c : *v) in >> c;
        for (double* c : {&m.yaw0, &m.yaw1, &m.pitch0, &m.pitch1}) in >> *c;
        if (!in) return out;
        out.mounts.push_back(m);
    }
}

std::string write_mounts(const game::MountSet& set) {
    std::ostringstream o;
    o << "hull";
    for (const auto* v : {&set.lo, &set.hi}) for (double c : *v) o << ' ' << c;
    o << '\n';
    for (const auto& m : set.mounts) {
        for (const auto* v : {&m.pos, &m.fwd, &m.up}) for (double c : *v) o << c << ' ';
        o << m.yaw0 << ' ' << m.yaw1 << ' ' << m.pitch0 << ' ' << m.pitch1 << '\n';
    }
    return o.str();
}

std::vector<game::PhaserMount> parse_hardpoints(const std::string& text) {
    // numbers of the call "<name>.<call>(a, b, …)"
    auto numbers = [&](const std::string& call, size_t want) {
        std::vector<double> v;
        const std::string head = call + "(";
        for (size_t p = text.find(head); p != std::string::npos; p = text.find(head, p + 1)) {
            if (p && (std::isalnum(static_cast<unsigned char>(text[p - 1])) || text[p - 1] == '_')) continue;
            const char* c = text.c_str() + p + head.size();
            for (char* end = nullptr; v.size() < want; c = end) {
                const double x = std::strtod(c, &end);
                if (end == c) break;
                v.push_back(x);
                while (*end == ',' || *end == ' ') ++end;
            }
            break;
        }
        return v;
    };
    std::vector<game::PhaserMount> out;
    const std::string make = " = App.PhaserProperty_Create";
    for (size_t p = text.find(make); p != std::string::npos; p = text.find(make, p + 1)) {
        const size_t line = text.rfind('\n', p) + 1;   // npos + 1 = 0
        const std::string name = text.substr(line, p - line);
        const auto pos = numbers(name + ".SetPosition", 3), fwd = numbers(name + "Forward.SetXYZ", 3), up = numbers(name + "Up.SetXYZ", 3);
        const auto w = numbers(name + ".SetArcWidthAngles", 2), h = numbers(name + ".SetArcHeightAngles", 2);
        if (pos.size() < 3 || fwd.size() < 3 || up.size() < 3 || w.size() < 2 || h.size() < 2) continue;
        constexpr double deg = 57.29577951308232, unit = 100;   // one length unit of the weapon file = 100 in the model; radians
        out.push_back({{pos[0] * unit, pos[2] * unit, pos[1] * unit}, {fwd[0], fwd[2], fwd[1]}, {up[0], up[2], up[1]}, w[0] * deg, w[1] * deg, h[0] * deg, h[1] * deg});
    }
    return out;
}

ForeignModel load_foreign_model(const std::string& file_and_skin) {
    const size_t bar = file_and_skin.rfind('|');
    const std::string path = file_and_skin.substr(0, bar);
    ForeignSkin skin;
    if (bar != std::string::npos)
        for (const ForeignSkin& s : read_skins(path)) if (s.name == file_and_skin.substr(bar + 1)) skin = s;
    std::vector<Mesh> meshes;
    NifModel nif = read_nif(formats::read_file(path));
    for (NifShape& s : nif.shapes) meshes.push_back({std::move(s.points), std::move(s.normals), std::move(s.uv), std::move(s.tris), s.texture, s.material.diffuse});
    if (meshes.empty()) throw FormatError("model without faces: " + path);

    std::map<std::string, fs::path> files;
    const fs::path dir = fs::path(path).parent_path();
    for (const auto& e : fs::directory_iterator(dir.empty() ? "." : dir))
        if (e.is_regular_file()) files[lower(e.path().filename().string())] = e.path();

    ForeignModel out;
    std::map<std::string, int> index;
    auto texture = [&](const std::string& name) {
        if (name.empty()) return -1;
        const auto [it, fresh] = index.emplace(lower(name), -1);
        if (!fresh) return it->second;
        const auto file = files.find(lower(name));
        if (file == files.end()) { out.missing.push_back(name); return -1; }
        ForeignModel::Texture t;
        const auto other = file->first == skin.texture ? files.find(skin.replacement) : files.end();
        t.image = read_tga(formats::read_file((other == files.end() ? file : other)->second.string()));
        std::string stem = file->first.substr(0, file->first.rfind('.'));
        const size_t glow = stem.find("_glow");
        if (glow != std::string::npos) stem.erase(glow, 5);
        else for (size_t i = 3; i < t.image.data.size(); i += 4) t.image.data[i] = 0;
        if (const auto s = files.find(stem + "_specular.tga"); s != files.end()) t.specular = read_tga(formats::read_file(s->second.string()));
        out.textures.push_back(std::move(t));
        return it->second = int(out.textures.size()) - 1;
    };
    add_normals(meshes);
    out.lo = {1e30f, 1e30f, 1e30f}; out.hi = {-1e30f, -1e30f, -1e30f};
    for (const Mesh& m : meshes) {
        ForeignModel::Part part;
        part.texture = m.uv.empty() ? -1 : texture(m.texture);
        part.color = m.color;
        auto add = [&](size_t i) {
            const V p = lightwave(m.points[i]);
            for (size_t k = 0; k < 3; ++k) { out.lo[k] = std::min(out.lo[k], p[k]); out.hi[k] = std::max(out.hi[k], p[k]); }
            part.verts.push_back({p, lightwave(m.normals[i]), i < m.uv.size() ? m.uv[i] : std::array<float, 2>{}});
        };
        if (m.tris.empty()) for (size_t i = 0; i < m.points.size(); ++i) add(i);
        else for (const auto& t : m.tris) for (uint16_t i : t) add(i);
        out.parts.push_back(std::move(part));
    }
    return out;
}

} // namespace sfa::remaster
