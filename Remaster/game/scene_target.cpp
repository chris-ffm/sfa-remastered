#include "scene_target.hpp"
#include "frame_bench.hpp"

#include <algorithm>
#include <optional>

namespace sfa::remaster {
namespace {

const char* kVs = R"(#version 330 core
out vec2 uv;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    uv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
})";

// downscaling (13 samples, low flicker); in the first step only what is above 1.1 stays (lit hull does not)
const char* kDownFs = R"(#version 330 core
in vec2 uv; out vec4 o;
uniform sampler2D src; uniform vec2 px; uniform int first;
vec3 s(float x, float y) {
    vec3 c = texture(src, uv + px * vec2(x, y)).rgb;
    if (first != 0) {
        float m = max(c.r, max(c.g, c.b));
        c = min(c * max(m - 1.1, 0.0) / max(m, 1e-4), vec3(24.0));
        c /= 1.0 + max(c.r, max(c.g, c.b)) * 0.15;   // damp single glaring points
    }
    return c;
}
void main() {
    vec3 c = s(0, 0) * 0.125;
    c += (s(-1, -1) + s(1, -1) + s(-1, 1) + s(1, 1)) * 0.125;
    c += (s(-2, 0) + s(2, 0) + s(0, -2) + s(0, 2)) * 0.0625;
    c += (s(-2, -2) + s(2, -2) + s(-2, 2) + s(2, 2)) * 0.03125;
    o = vec4(c, 1.0);
})";

const char* kUpFs = R"(#version 330 core
in vec2 uv; out vec4 o;
uniform sampler2D src; uniform vec2 px; uniform float gain;
void main() {
    vec3 c = texture(src, uv).rgb * 4.0;
    for (int i = -1; i <= 1; i += 2) c += (texture(src, uv + px * vec2(i, 0)).rgb + texture(src, uv + px * vec2(0, i)).rgb) * 2.0;
    for (int i = -1; i <= 1; i += 2) for (int k = -1; k <= 1; k += 2) c += texture(src, uv + px * vec2(i, k)).rgb;
    o = vec4(c / 16.0 * gain, 1.0);
})";

const char* kFinalFs = R"(#version 330 core
in vec2 uv; out vec4 o;
uniform sampler2D src, bloom, ramp; uniform float glow;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float lut(float v) { return texture(ramp, vec2((v * 63.0 + 0.5) / 64.0, 0.5)).r; }
void main() {
    vec3 c = max(texture(src, uv).rgb + (glow > 0.0 ? texture(bloom, uv).rgb * glow : vec3(0.0)), vec3(0.0));
    c = mix(c, 0.7 + 0.3 * (1.0 - exp(-(c - 0.7) / 0.3)), step(0.7, c));   // shoulder: unchanged up to 0.7, above it softly towards 1
    float m = max(c.r, max(c.g, c.b));
    c = pow(c, vec3(1.0 / 2.2));
    c = vec3(lut(c.r), lut(c.g), lut(c.b));
    if (m > 0.0) c += (hash(gl_FragCoord.xy) - 0.5) / 255.0;                 // against steps in dark gradients
    o = vec4(c, 1.0);
})";

constexpr GLint kLight = GL_R11F_G11F_B10F;   // half the size of RGBA16F; the output noise hides its coarser steps, nobody reads the alpha

GLuint texture(int w, int h, GLint internal) {
    GLuint t = 0;
    gl::GenTextures(1, &t);
    gl::BindTexture(GL_TEXTURE_2D, t);
    gl::TexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
    for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
    for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
    return t;
}

} // namespace

bool SceneTarget::init(std::string& err) {
    down_ = gl::program(kVs, kDownFs, err);
    if (down_) up_ = gl::program(kVs, kUpFs, err);
    if (up_) final_ = gl::program(kVs, kFinalFs, err);
    if (!final_) { err = "scene target: " + err; return false; }
    if (!flare_.init(err)) return false;
    gl::GenVertexArrays(1, &vao_);
    ramp_tex_ = texture(64, 1, GL_RGBA8);
    return true;
}

void SceneTarget::set_quality(int samples, float glow) {
    if (samples != samples_) w_ = 0;   // resize creates the target anew
    samples_ = samples;
    glow_ = glow;
}

void SceneTarget::resize(int w, int h) {
    if (w == w_ && h == h_) return;
    w_ = w; h_ = h;
    for (auto& l : levels_) { gl::DeleteTextures(1, &l.tex); gl::DeleteFramebuffers(1, &l.fbo); }
    levels_.clear();
    for (int i = 0; i < 7 && (i == 0 || (w >= 8 && h >= 8)); ++i, w /= 2, h /= 2) {
        Level l{texture(w, h, kLight), 0, w, h};
        gl::GenFramebuffers(1, &l.fbo);
        gl::BindFramebuffer(GL_FRAMEBUFFER, l.fbo);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, l.tex, 0);
        levels_.push_back(l);
    }
    if (!ms_fbo_) { gl::GenFramebuffers(1, &ms_fbo_); gl::GenRenderbuffers(1, &ms_color_); gl::GenRenderbuffers(1, &ms_depth_); }
    GLint samples = 0;
    gl::GetIntegerv(GL_MAX_SAMPLES, &samples);
    samples = std::min(samples, samples_);
    gl::BindRenderbuffer(GL_RENDERBUFFER, ms_color_);
    gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, kLight, w_, h_);
    gl::BindRenderbuffer(GL_RENDERBUFFER, ms_depth_);
    gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w_, h_);
    gl::BindFramebuffer(GL_FRAMEBUFFER, ms_fbo_);
    gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms_color_);
    gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, ms_depth_);
}

void SceneTarget::begin() {
    gl::BindFramebuffer(GL_FRAMEBUFFER, ms_fbo_);
    gl::Viewport(0, 0, w_, h_);
    gl::ClearColor(0, 0, 0, 1);
    gl::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void SceneTarget::present(const std::array<int, 4>& vp, const formats::Rgba& ramp, const std::vector<LensFlare::Source>& flares) {
    std::optional<FrameBench::Span> part(std::in_place, "resolve edges");
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, ms_fbo_);
    gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, levels_[0].fbo);
    gl::BlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    part.reset();
    part.emplace("bloom");
    gl::Disable(GL_DEPTH_TEST);
    gl::Disable(GL_BLEND);
    gl::BindVertexArray(vao_);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::UseProgram(down_);
    gl::Uniform1i(gl::location(down_, "src"), 0);
    for (size_t i = 1; glow_ > 0 && i < levels_.size(); ++i) {
        const Level &a = levels_[i - 1], &b = levels_[i];
        gl::BindFramebuffer(GL_FRAMEBUFFER, b.fbo);
        gl::Viewport(0, 0, b.w, b.h);
        gl::BindTexture(GL_TEXTURE_2D, a.tex);
        gl::Uniform2f(gl::location(down_, "px"), 1.f / float(a.w), 1.f / float(a.h));
        gl::Uniform1i(gl::location(down_, "first"), i == 1 ? 1 : 0);
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
    }
    gl::UseProgram(up_);
    gl::Uniform1i(gl::location(up_, "src"), 0);
    gl::Uniform1f(gl::location(up_, "gain"), 0.62f);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_ONE, GL_ONE);
    for (size_t i = levels_.size() - 1; glow_ > 0 && i >= 2 && i < levels_.size(); --i) {
        const Level &a = levels_[i], &b = levels_[i - 1];
        gl::BindFramebuffer(GL_FRAMEBUFFER, b.fbo);
        gl::Viewport(0, 0, b.w, b.h);
        gl::BindTexture(GL_TEXTURE_2D, a.tex);
        gl::Uniform2f(gl::location(up_, "px"), 1.f / float(a.w), 1.f / float(a.h));
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
    }
    gl::Disable(GL_BLEND);
    part.reset();
    part.emplace("output");
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::Viewport(vp[0], vp[1], vp[2], vp[3]);
    gl::UseProgram(final_);
    gl::Uniform1i(gl::location(final_, "src"), 0);
    gl::Uniform1i(gl::location(final_, "bloom"), 1);
    gl::Uniform1f(gl::location(final_, "glow"), glow_);
    gl::Uniform1i(gl::location(final_, "ramp"), 2);
    gl::ActiveTexture(GL_TEXTURE2);
    gl::BindTexture(GL_TEXTURE_2D, ramp_tex_);
    gl::PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 64, 1, GL_RGBA, GL_UNSIGNED_BYTE, ramp.data.data());
    gl::ActiveTexture(GL_TEXTURE1);
    gl::BindTexture(GL_TEXTURE_2D, levels_[std::min<size_t>(1, levels_.size() - 1)].tex);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindTexture(GL_TEXTURE_2D, levels_[0].tex);
    gl::DrawArrays(GL_TRIANGLES, 0, 3);
    gl::BindVertexArray(0);
    flare_.draw(flares, levels_[0].tex, ramp_tex_, float(vp[2]) / float(std::max(vp[3], 1)));
}

} // namespace sfa::remaster
