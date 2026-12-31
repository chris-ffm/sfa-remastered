#include "nif.hpp"

#include "formats/image.hpp"

#include <cstring>
#include <map>
#include <algorithm>
#include <optional>

namespace sfa::remaster {

namespace {

using formats::FormatError;

struct Reader {
    const std::vector<uint8_t>& d;
    size_t p = 0;
    void need(size_t n) const { if (p + n > d.size()) throw FormatError("NIF: file ends in the middle of a block"); }
    uint8_t u8() { need(1); return d[p++]; }
    uint16_t u16() { need(2); uint16_t v; std::memcpy(&v, &d[p], 2); p += 2; return v; }
    uint32_t u32() { need(4); uint32_t v; std::memcpy(&v, &d[p], 4); p += 4; return v; }
    float f32() { need(4); float v; std::memcpy(&v, &d[p], 4); p += 4; return v; }
    std::array<float, 3> v3() { return {f32(), f32(), f32()}; }
    std::string str() {
        const uint32_t n = u32();
        if (n > 4096) throw FormatError("NIF: implausible string length");
        need(n);
        std::string s(reinterpret_cast<const char*>(&d[p]), n);
        p += n;
        return s;
    }
    std::vector<uint32_t> refs() {
        const uint32_t n = u32();
        if (n > 65536) throw FormatError("NIF: implausible reference list");
        std::vector<uint32_t> r(n);
        for (auto& x : r) x = u32();
        return r;
    }
};

// references are the ids of the blocks (in the file the memory addresses at export), 0 = none.
struct Block {
    std::string type;
    std::string name;
    // NiAVObject
    std::array<float, 3> t{};
    std::array<float, 9> r{1, 0, 0, 0, 1, 0, 0, 0, 1};
    float s = 1;
    std::vector<uint32_t> props, children;
    uint32_t data = 0;    // NiTriShape → NiTriShapeData
    uint32_t image = 0;   // NiTextureProperty → NiImage
    std::string file;     // NiImage
    NifMaterial mat;      // NiMaterialProperty
    // NiTriShapeData
    std::vector<std::array<float, 3>> verts, norms;
    std::vector<std::array<float, 2>> uv;
    std::vector<std::array<uint16_t, 3>> tris;
};

void read_net(Reader& rd, Block& b) {
    b.name = rd.str();
    rd.u32();   // Zusatzdaten
    rd.u32();   // Controller
}

void read_av(Reader& rd, Block& b) {
    read_net(rd, b);
    rd.u16();   // Flags
    b.t = rd.v3();
    for (auto& x : b.r) x = rd.f32();
    b.s = rd.f32();
    rd.v3();    // velocity
    b.props = rd.refs();
    if (rd.u32()) throw FormatError("NIF: bounding volume not supported");
}

void read_shape_data(Reader& rd, Block& b) {
    const uint16_t nv = rd.u16();
    auto vec3s = [&](std::vector<std::array<float, 3>>& out) { out.resize(nv); for (auto& v : out) v = rd.v3(); };
    if (rd.u32()) vec3s(b.verts);
    if (rd.u32()) vec3s(b.norms);
    rd.v3(); rd.f32();   // centre, radius
    if (rd.u32()) for (uint32_t i = 0; i < 4u * nv; ++i) rd.f32();   // vertex colours (not used by BC)
    const uint16_t nsets = rd.u16();
    if (rd.u32())   // the value is not a clean 0/1 in BC (55…133), only ≠ 0 counts
        for (uint16_t k = 0; k < nsets; ++k)
            for (uint16_t i = 0; i < nv; ++i) {
                const float u = rd.f32(), v = rd.f32();
                if (k == 0) b.uv.push_back({u, v});
            }
    const uint16_t nt = rd.u16();
    if (rd.u32() != 3u * nt) throw FormatError("NIF: triangle point count does not match");
    b.tris.resize(nt);
    for (auto& t : b.tris) {
        t = {rd.u16(), rd.u16(), rd.u16()};
        if (t[0] >= nv || t[1] >= nv || t[2] >= nv) throw FormatError("NIF: triangle refers to a missing point");
    }
    for (uint16_t g = rd.u16(); g > 0; --g) for (uint16_t k = rd.u16(); k > 0; --k) rd.u16();   // groups of equal points
}

Block read_block(Reader& rd, const std::string& type) {
    Block b;
    b.type = type;
    if (type == "NiNode") {
        read_av(rd, b);
        b.children = rd.refs();
        rd.refs();   // effects
    } else if (type == "NiTriShape") {
        read_av(rd, b);
        b.data = rd.u32();
    } else if (type == "NiTriShapeData") {
        read_shape_data(rd, b);
    } else if (type == "NiZBufferProperty" || type == "NiSpecularProperty") {   // switch only
        read_net(rd, b); rd.u16();
    } else if (type == "NiTextureModeProperty") {
        read_net(rd, b); rd.u16(); rd.u16(); rd.u16();
    } else if (type == "NiVertexColorProperty") {
        read_net(rd, b); rd.u16(); rd.u32(); rd.u32();
    } else if (type == "NiMaterialProperty") {
        read_net(rd, b); rd.u16();
        b.mat.ambient = rd.v3(); b.mat.diffuse = rd.v3(); b.mat.specular = rd.v3(); b.mat.emissive = rd.v3();
        b.mat.gloss = rd.f32(); b.mat.alpha = rd.f32();
    } else if (type == "NiTextureProperty") {
        read_net(rd, b); rd.u16();
        b.image = rd.u32();
    } else if (type == "NiMultiTextureProperty") {   // further layers (glow pictures from the authoring program): only skipped, colour and light are in NiTextureProperty
        read_net(rd, b); rd.u16();
        const uint32_t n = rd.u32();
        if (n > 16) throw FormatError("NIF: implausible number of texture layers");
        for (uint32_t i = 0; i < n; ++i)
            if (rd.u32()) { for (int k = 0; k < 4; ++k) rd.u32(); for (int k = 0; k < 3; ++k) rd.u16(); }   // picture, tiling, filter, coordinate set, three short values
    } else if (type == "NiDirectionalLight" || type == "NiAmbientLight") {   // lamps of the authoring scene: only skipped
        read_av(rd, b);
        rd.refs();   // lit nodes
        rd.f32(); rd.v3(); rd.v3(); rd.v3();   // strength, ambient, diffuse and specular colour
    } else if (type == "NiImage") {
        if (!rd.u8()) throw FormatError("NIF: embedded pictures not supported");
        b.file = rd.str();
        rd.u32(); rd.f32();
    } else {
        throw FormatError("NIF: block type not supported: " + type);
    }
    return b;
}

using M = std::array<float, 9>;
using V = std::array<float, 3>;

// Assumption: matrix stored row by row, applied as matrix · column vector. In the BC ships all matrices are identity.
V mul(const M& m, const V& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
M mul(const M& a, const M& b) {
    M r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[size_t(i * 3 + j)] = a[size_t(i * 3)] * b[size_t(j)] + a[size_t(i * 3 + 1)] * b[size_t(3 + j)] + a[size_t(i * 3 + 2)] * b[size_t(6 + j)];
    return r;
}

struct Xform {
    M r{1, 0, 0, 0, 1, 0, 0, 0, 1};
    V t{};
    float s = 1;
    V apply(const V& v) const { const V q = mul(r, v); return {q[0] * s + t[0], q[1] * s + t[1], q[2] * s + t[2]}; }
};

} // namespace

NifModel read_nif(const std::vector<uint8_t>& file) {
    static const char magic[] = "NetImmerse File Format, Version 3.1";
    if (file.size() < sizeof(magic) || std::memcmp(file.data(), magic, sizeof(magic) - 1) != 0)
        throw FormatError("NIF: not a NetImmerse 3.1 file");
    static const char end_of_header[] = "All Rights Reserved\n";
    const auto hit = std::search(file.begin(), file.end(), end_of_header, end_of_header + sizeof(end_of_header) - 1);
    if (hit == file.end()) throw FormatError("NIF: file header without end");

    Reader rd{file, size_t(hit - file.begin()) + sizeof(end_of_header) - 1};
    std::map<uint32_t, Block> blocks;
    std::vector<uint32_t> roots;
    bool next_is_root = false;
    for (;;) {
        const std::string type = rd.str();
        if (type == "Top Level Object") { next_is_root = true; continue; }
        if (type == "End Of File") break;
        const uint32_t id = rd.u32();
        blocks[id] = read_block(rd, type);
        if (next_is_root) { roots.push_back(id); next_is_root = false; }
    }

    NifModel out;
    auto get = [&](uint32_t id) -> const Block* { const auto it = blocks.find(id); return it == blocks.end() ? nullptr : &it->second; };
    struct Inherited { std::string texture; std::optional<NifMaterial> mat; };
    auto visit = [&](auto&& self, uint32_t id, const Xform& parent, Inherited inh, int depth) -> void {
        const Block* b = get(id);
        if (!b || depth > 64) return;
        if (b->type != "NiNode" && b->type != "NiTriShape") return;
        for (uint32_t pr : b->props) {
            const Block* p = get(pr);
            if (!p) continue;
            if (p->type == "NiMaterialProperty") inh.mat = p->mat;
            if (p->type == "NiTextureProperty") { const Block* im = get(p->image); inh.texture = im ? im->file : ""; }
        }
        const bool ident = b->t == V{} && b->s == 1 && b->r == M{1, 0, 0, 0, 1, 0, 0, 0, 1};
        out.transformed_nodes += ident ? 0 : 1;
        Xform x;
        x.r = mul(parent.r, b->r);
        x.s = parent.s * b->s;
        x.t = parent.apply(b->t);
        if (b->type == "NiNode") {
            for (uint32_t c : b->children) self(self, c, x, inh, depth + 1);
            return;
        }
        const Block* d = get(b->data);
        if (!d || d->type != "NiTriShapeData" || d->verts.empty()) return;
        NifShape sh;
        sh.name = b->name;
        sh.texture = inh.texture;
        if (inh.mat) sh.material = *inh.mat;
        for (const auto& v : d->verts) sh.points.push_back(x.apply(v));
        for (const auto& n : d->norms) sh.normals.push_back(mul(x.r, n));
        sh.uv = d->uv;
        sh.tris = d->tris;
        out.shapes.push_back(std::move(sh));
    };
    for (uint32_t r : roots) visit(visit, r, Xform{}, Inherited{}, 0);
    return out;
}

} // namespace sfa::remaster
