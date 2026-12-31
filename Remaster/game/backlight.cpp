#include "backlight.hpp"

#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace sfa::remaster {

std::vector<float> backlight_picture(int number) {
    const auto fract = [](float x) { return x - std::floor(x); };
    const auto chance = [&](float x, float y) {
        float q[3] = {fract(x * .1031f + float(number) * .137f), fract(y * .1031f + float(number) * .137f), fract(x * .1031f + float(number) * .137f)};
        const float d = q[0] * (q[1] + 33.33f) + q[1] * (q[2] + 33.33f) + q[2] * (q[0] + 33.33f);
        for (float& v : q) v += d;
        return fract((q[0] + q[1]) * q[2]);
    };
    const auto grain = [&](float x, float y) {
        const float ix = std::floor(x), iy = std::floor(y);
        float fx = x - ix, fy = y - iy;
        fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
        return std::lerp(std::lerp(chance(ix, iy), chance(ix + 1, iy), fx), std::lerp(chance(ix, iy + 1), chance(ix + 1, iy + 1), fx), fy);
    };
    constexpr float kGridX = 118, kGridY = 92;
    std::vector<float> out;
    out.reserve(size_t(kBacklightW) * kBacklightH);
    for (int py = 0; py < kBacklightH; ++py)
        for (int px = 0; px < kBacklightW; ++px) {
            const float x = (float(px) + .5f) * 640 / kBacklightW, y = (float(py) + .5f) * 480 / kBacklightH;
            float lamps = 0;
            for (int n = 0; n < 9; ++n) {
                const float ix = std::floor(x / kGridX) + float(n % 3 - 1), iy = std::floor(y / kGridY) + float(n / 3 - 1);
                const float dx = (x - (ix + .5f + .6f * (chance(ix, iy) - .5f)) * kGridX) / 74, dy = (y - (iy + .5f + .6f * (chance(ix + 17, iy + 17) - .5f)) * kGridY) / 58;
                lamps += (.7f + .6f * chance(ix + 41, iy + 41)) * std::exp(-dx * dx - dy * dy);
            }
            const float film = grain(x / 61, y / 61) + .6f * grain(x / 19, y / 19) - .8f;   // unevenly thick print
            out.push_back(.62f + .52f * lamps + .14f * film);
        }
    return out;
}

void backlight_program(GLuint program) {
    gl::UseProgram(program);
    gl::Uniform1i(gl::location(program, "backlight_map"), kBacklightUnit);
}

void bind_backlight(float number) {
    if (number <= 0) return;
    static std::map<int, GLuint> pictures;
    const auto [it, fresh] = pictures.try_emplace(int(number));
    gl::ActiveTexture(GLenum(GL_TEXTURE0 + kBacklightUnit));
    if (fresh) gl::GenTextures(1, &it->second);
    gl::BindTexture(GL_TEXTURE_2D, it->second);
    if (fresh) {
        gl::PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl::TexImage2D(GL_TEXTURE_2D, 0, GL_R16F, kBacklightW, kBacklightH, 0, GL_RED, GL_FLOAT, backlight_picture(int(number)).data());
        for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        for (const GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
    }
    gl::ActiveTexture(GL_TEXTURE0);
}

} // namespace sfa::remaster
