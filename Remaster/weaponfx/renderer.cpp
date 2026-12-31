#include "weaponfx.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#if defined(_WIN32)
#define WEAPONFX_GL __stdcall
#else
#define WEAPONFX_GL
#endif

namespace weaponfx {
const std::string& fragment_source();   // weapons.cpp: shipped or from load_dir
namespace {

constexpr unsigned char kVertex[] = {
#include "effects_vert.inc"
    0};

// only what is needed here, so that the module works without GL headers
namespace gl {
constexpr unsigned kFloat = 0x1406, kTriangleStrip = 5, kBlend = 0x0BE2, kOne = 1, kOneMinusSrcAlpha = 0x0303, kArrayBuffer = 0x8892, kStreamDraw = 0x88E0,
                   kVertexShader = 0x8B31, kFragmentShader = 0x8B30, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82;
#define WEAPONFX_GL_FUNCS(X)                                                                                                       \
    X(unsigned, CreateShader, (unsigned)) X(void, ShaderSource, (unsigned, int, const char* const*, const int*))                  \
    X(void, CompileShader, (unsigned)) X(void, GetShaderiv, (unsigned, unsigned, int*))                                           \
    X(void, GetShaderInfoLog, (unsigned, int, int*, char*)) X(void, DeleteShader, (unsigned)) X(unsigned, CreateProgram, ())      \
    X(void, AttachShader, (unsigned, unsigned)) X(void, LinkProgram, (unsigned)) X(void, GetProgramiv, (unsigned, unsigned, int*)) \
    X(void, GetProgramInfoLog, (unsigned, int, int*, char*)) X(void, UseProgram, (unsigned)) X(void, DeleteProgram, (unsigned))                                      \
    X(int, GetUniformLocation, (unsigned, const char*)) X(void, Uniform1i, (int, int)) X(void, Uniform1f, (int, float))           \
    X(void, Uniform2f, (int, float, float)) X(void, Uniform3f, (int, float, float, float)) X(void, UniformMatrix4fv, (int, int, unsigned char, const float*))             \
    X(void, GenVertexArrays, (int, unsigned*)) X(void, BindVertexArray, (unsigned)) X(void, GenBuffers, (int, unsigned*))         \
    X(void, BindBuffer, (unsigned, unsigned)) X(void, BufferData, (unsigned, std::ptrdiff_t, const void*, unsigned))              \
    X(void, EnableVertexAttribArray, (unsigned)) X(void, VertexAttribPointer, (unsigned, int, unsigned, unsigned char, int, const void*)) \
    X(void, DrawArrays, (unsigned, int, int)) X(void, Enable, (unsigned)) X(void, BlendFunc, (unsigned, unsigned))
#define X(ret, name, args) ret(WEAPONFX_GL* name) args = nullptr;
WEAPONFX_GL_FUNCS(X)
#undef X

bool load(Renderer::Loader loader) {
    bool ok = true;
#define X(ret, name, args) name = reinterpret_cast<ret(WEAPONFX_GL*) args>(loader("gl" #name)); ok = ok && name;
    WEAPONFX_GL_FUNCS(X)
#undef X
    return ok;
}

unsigned shader(unsigned kind, const char* src, std::string& err) {
    const unsigned s = CreateShader(kind);
    ShaderSource(s, 1, &src, nullptr);
    CompileShader(s);
    int ok = 0;
    GetShaderiv(s, kCompileStatus, &ok);
    if (ok) return s;
    char log[2048] = {0};
    GetShaderInfoLog(s, sizeof log, nullptr, log);
    err = log;
    DeleteShader(s);
    return 0;
}

unsigned program(std::string& err) {
    const unsigned v = shader(kVertexShader, reinterpret_cast<const char*>(kVertex), err), f = v ? shader(kFragmentShader, fragment_source().c_str(), err) : 0;
    if (!f) return 0;
    const unsigned p = CreateProgram();
    AttachShader(p, v);
    AttachShader(p, f);
    LinkProgram(p);
    DeleteShader(v);
    DeleteShader(f);
    int ok = 0;
    GetProgramiv(p, kLinkStatus, &ok);
    if (ok) return p;
    char log[2048] = {0};
    GetProgramInfoLog(p, sizeof log, nullptr, log);
    err = log;
    return 0;
}
} // namespace gl

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float length(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
Vec3 unit(const Vec3& a, const Vec3& fallback) { const float l = length(a); return l > 1e-6f ? Vec3{a[0] / l, a[1] / l, a[2] / l} : fallback; }
Vec3 add(const Vec3& a, const Vec3& b, float k) { return {a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k}; }
Vec3 pale(const Vec3& c) { return add({0.45f, 0.45f, 0.45f}, c, 0.55f); }

struct Tones { Vec3 outer, shell, core; };
Tones tones(const Weapon& w, const Vec3& c) {
    if (w.own_colors || is_red(c)) return {w.red[0], w.red[1], w.red[2]};
    return {c, add(c, {1, 1, 1}, 0.22f), add(c, {1, 1, 1}, 0.8f)};
}

} // namespace

// pure screen colours (255,0,0) look hard as light; a touch of the other channels turns them into embers, ice blue and poison green
Vec3 light_color(float r, float g, float b) {
    Vec3 c{std::pow(r, 2.2f), std::pow(g, 2.2f), std::pow(b, 2.2f)};
    const float m = std::max({c[0], c[1], c[2], 1e-3f});
    for (auto& x : c) x /= m;
    return {std::min(1.f, c[0] + 0.05f * c[1] + 0.10f * c[2]), std::min(1.f, c[1] + 0.16f * c[0] + 0.30f * c[2]), std::min(1.f, c[2] + 0.05f * c[0] + 0.16f * c[1])};
}

bool is_red(const Vec3& c) { return c[0] > 0.9f && c[1] < 0.3f && c[2] < 0.3f; }
float seed_of(uint64_t id) { return float((id * 2654435761u) % 9973u) / 9973.f; }

bool is_beam(const Weapon& w) { return w.look == Look::Beam || w.look == Look::Arc || w.look == Look::Rings; }

float beam_strength(const Weapon& w, double since_hit) {
    if (w.fade <= 0) return since_hit <= double(w.hold) ? 1.f : 0.f;
    return float(std::clamp((double(w.hold) + double(w.fade) - since_hit) / double(w.fade), 0.0, 1.0));
}

bool Renderer::init(Loader loader, std::string& err) {
    if (!gl::load(loader)) { err = "OpenGL functions missing (3.3 Core required)"; return false; }
    prog_ = gl::program(err);
    if (!prog_) return false;
    gl::GenVertexArrays(1, &vao_);
    gl::GenBuffers(1, &vbo_);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(gl::kArrayBuffer, vbo_);
    gl::EnableVertexAttribArray(0);
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(0, 3, gl::kFloat, 0, 5 * sizeof(float), nullptr);
    gl::VertexAttribPointer(1, 2, gl::kFloat, 0, 5 * sizeof(float), reinterpret_cast<const void*>(3 * sizeof(float)));
    gl::BindVertexArray(0);
    return true;
}

bool Renderer::reload(std::string& err) {
    const unsigned p = gl::program(err);
    if (!p) return false;
    gl::DeleteProgram(prog_);
    prog_ = p;
    return true;
}

void Renderer::begin(double seconds) {
    quads_.clear();
    sorted_ = false;
    time_ = float(std::fmod(seconds, 3600.0));
}

void Renderer::beam(const Weapon& w, const Vec3& from, const Vec3& to, const Vec3& light, const Beam& s) {
    if (s.strength <= 0) return;
    const float flick = 0.8f + 0.2f * std::sin(time_ * 90.f + s.seed * 20.f);
    const bool fresh = s.age < 0.15f;
    const Tones t = tones(w, light);
    quads_.push_back({w.look == Look::Arc ? kArc : w.look == Look::Rings ? kRings : kBeam, from, to, w.half, 0, s.seed, s.strength, t.outer, t.shell, t.core});
    if (s.muzzle) quads_.push_back({kGlow, from, from, fresh ? 20.f : 9.f, 0, s.seed, s.strength * (fresh ? 1.f : 0.6f) * flick, t.shell});
    if (s.hit) quads_.push_back({kGlow, to, to, 30.f, 0, s.seed, s.strength * flick, t.shell});
}

void Renderer::bolt(const Weapon& w, const Vec3& tail, const Vec3& head, const Vec3& light, float age, float seed, bool hit) {
    const bool pulse = w.look == Look::Pulse;
    quads_.push_back({pulse ? kPulse : kBolt, tail, head, w.half, 0, seed, 1, light});
    if (pulse && age < 0.2f) quads_.push_back({kGlow, tail, tail, 26.f, 0, seed, 1 - age / 0.2f, light});
    const Vec3 back = add(head, unit(sub(tail, head), {0, 0, 0}), std::min(w.half * 0.8f, length(sub(tail, head))));
    if (!pulse) quads_.push_back({kGlow, back, back, w.half * 2.4f, 0, seed, 0.5f * std::clamp(length(head) / 600.f, 0.15f, 1.f), pale(light)});   // round head, weaker close in front of the camera
    if (hit) quads_.push_back({kGlow, head, head, 22.f, 0, seed, 0.8f, light});
}

void Renderer::muzzle_flash(const Vec3& pos, const Vec3& light, float age, float seed) {
    if (age < 0.12f) quads_.push_back({kGlow, pos, pos, 60.f, 0, seed, 1 - age / 0.12f, pale(light)});
}

void Renderer::torpedo(const Weapon& w, const Vec3& pos, const Vec3& velocity, const Vec3& light, float age, float seed) {
    const float half = w.grow_seconds > 0 ? w.half_start + (w.half - w.half_start) * std::min(1.f, age / w.grow_seconds) : w.half;
    if (const float speed = length(velocity); w.trail > 0 && speed > 1e-6f)   // no further back than the launch
        quads_.push_back({kTrail, add(pos, velocity, -std::min(age * speed, w.trail) / speed), pos, 4.5f, 0, seed, 1, light});
    const Tones t = tones(w, light);
    const Kind film = w.look == Look::Photon ? kPhoton : w.look == Look::Flare ? kFlare : w.look == Look::Pod ? kPod : w.look == Look::Storm ? kStorm : kStar;
    if (film != kStar) quads_.push_back({film, pos, pos, half, std::fmod(time_ * w.spin, 360.f) * 0.0174533f, seed, 1, t.outer, t.shell, t.core, unit(velocity, {0, 0, 0})});
    else quads_.push_back({w.look == Look::Plasma ? kPlasma : kStar, pos, pos, half, 0, seed, 1, light});
}

void Renderer::explosion(const Vec3& pos, float radius, float progress, float seed, bool small) {
    // translucent close in front of the camera (hit on the own ship), so that the picture does not turn white
    const float half = radius * 1.7f, near = std::clamp(length(pos) / (half * 2.5f), 0.f, 1.f);
    quads_.push_back({small ? kSpark : kBlast, pos, pos, half, progress, seed, 0.06f + 0.94f * near * near, {1, 1, 1}});
}

void Renderer::draw(const View& view) {
    if (quads_.empty()) return;
    if (!sorted_) std::stable_sort(quads_.begin(), quads_.end(), [](const Quad& a, const Quad& b) { return std::min(a.a[2], a.b[2]) < std::min(b.a[2], b.b[2]); });   // from far to near
    sorted_ = true;
    gl::UseProgram(prog_);
    auto U = [&](const char* n) { return gl::GetUniformLocation(prog_, n); };
    gl::UniformMatrix4fv(U("u_face"), 1, 0, view.face.data());
    gl::UniformMatrix4fv(U("u_proj"), 1, 0, view.proj.data());
    gl::Uniform1f(U("u_fcoef"), view.log_depth);
    gl::Uniform1f(U("u_time"), time_);
    gl::Uniform1i(U("u_fog"), view.fog.on ? 1 : 0);
    gl::Uniform1f(U("u_fog_max"), view.fog.max);
    gl::Uniform1f(U("u_fog_far"), view.fog.far);
    gl::Enable(gl::kBlend);
    gl::BlendFunc(gl::kOne, gl::kOneMinusSrcAlpha);
    gl::BindVertexArray(vao_);
    gl::BindBuffer(gl::kArrayBuffer, vbo_);
    for (const Quad& q : quads_) {
        std::array<float, 20> v{};
        size_t n = 0;
        auto put = [&](const Vec3& p, float x, float y) { for (float f : {p[0], p[1], p[2], x, y}) v[n++] = f; };
        const bool band = q.kind == kBeam || q.kind == kBolt || q.kind == kPulse || q.kind == kTrail || q.kind == kArc || q.kind == kRings;
        if (band) {
            const Vec3 d = sub(q.b, q.a), mid = add(q.a, d, 0.5f);
            for (const auto& [p, x] : {std::pair<Vec3, float>{q.a, 0.f}, {q.b, 1.f}}) {
                const Vec3 side = unit(cross(d, p), unit(cross(d, mid), {1, 0, 0}));
                const float half = std::max(q.half, length(p) * view.pixel * 3.5f);   // far away not thinner than a few pixels
                put(add(p, side, -half), x, -1); put(add(p, side, half), x, 1);
            }
        } else {
            const Vec3 n0 = unit(q.a, {0, 0, -1});
            const Vec3 e1 = unit(cross(std::abs(n0[1]) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n0), {1, 0, 0}), e2 = cross(n0, e1);
            const float half = q.kind == kBlast || q.kind == kSpark ? q.half : std::max(q.half, length(q.a) * view.pixel * 7.f);
            gl::Uniform2f(U("u_axis"), -(q.dir[0] * e1[0] + q.dir[1] * e1[1] + q.dir[2] * e1[2]), q.dir[0] * e2[0] + q.dir[1] * e2[1] + q.dir[2] * e2[2]);   // flight direction in the picture
            for (const auto& [x, y] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}}) put(add(add(q.a, e1, -x * half), e2, y * half), x, y);
        }
        gl::Uniform1i(U("u_kind"), int(q.kind));
        for (const auto& [name, c] : {std::pair{"u_color", &q.color}, {"u_shell", &q.shell}, {"u_core", &q.core}, {"u_from", &q.a}, {"u_to", &q.b}}) gl::Uniform3f(U(name), (*c)[0], (*c)[1], (*c)[2]);
        gl::Uniform1f(U("u_age"), q.age);
        gl::Uniform1f(U("u_seed"), q.seed);
        gl::Uniform1f(U("u_strength"), q.strength);
        gl::Uniform1f(U("u_half"), q.half);
        gl::Uniform1f(U("u_len"), length(sub(q.b, q.a)));
        gl::Uniform1f(U("u_bias"), band ? 0.f : q.kind == kBlast || q.kind == kSpark || q.kind == kPlasma ? q.half * 0.45f : 8.f);   // do not cut pictures at the hull
        gl::BufferData(gl::kArrayBuffer, sizeof v, v.data(), gl::kStreamDraw);
        gl::DrawArrays(gl::kTriangleStrip, 0, 4);
    }
    gl::BindVertexArray(0);
}

} // namespace weaponfx
