#include "alert_light.hpp"
#include "vector_graphics.hpp"

#include <algorithm>
#include <cmath>

namespace sfa::remaster {

namespace {
std::vector<std::array<float, 4>> screens_of(int overlay) {   // Engine::bridge_screen
    switch (overlay) {
    case 1: return {{97, 19, 542, 455}};                                                   // communication
    case 2: return {{5.5f, 108, 632, 371}};                                                // engineering
    case 3: return {{28, 26, 190, 298}, {24, 366, 209, 443}, {256, 70, 614, 443}};         // helm
    case 4: return {{12, 112, 476, 397}, {507, 112, 632, 396}};                            // science
    case 5: return {{9, 104, 631.5f, 379}};                                                // library
    case 7: return {{20, 16, 398, 462}, {489, 36, 597, 448}};                              // Navigation
    case 9: return {{34, 46, 420, 434}, {441, 46, 603, 434}};                              // menu out of the flight
    default: return {};
    }
}
}

// mission films are named m<mission><speaker><number>. Foreign speakers appear in the painted frame of the main viewer, the crew at its station;
// briefings (in, ro, ki, ch, sl) and space films do not play on the bridge. After viewing all films of the CDs.
BridgeShot bridge_shot(const std::string& name) {
    if (name == "fed" || name == "gorn" || name == "klingon" || name == "romulan" || name == "m05sc014") return BridgeShot::Viewer;
    if (name == "m29co042") return BridgeShot::Science;
    if (name.size() != 8 || name[0] != 'm' || name.find_first_not_of("0123456789", 5) != std::string::npos) return BridgeShot::None;
    const std::string who = name.substr(3, 2);
    if (who == "sc") return BridgeShot::Science;
    if (who == "co") return BridgeShot::Comm;
    if (who == "en") return BridgeShot::Engineering;
    if (who == "ca") return BridgeShot::Captain;
    for (const char* v : {"al", "br", "cl", "cv", "dk", "ef", "em", "hr", "jl", "jm", "kk", "km", "ko", "mc", "mh", "ni", "te", "tg", "va", "vl", "za", "zo"})
        if (who == v) return BridgeShot::Viewer;
    return BridgeShot::None;
}

double alert_pulse(uint32_t ms) {
    return .9 + .1 * std::cos((double(ms % kAlertCycle) / kAlertCycle - .62) * 2 * 3.14159265358979);
}

Ambience AlertLight::update(const engine::Engine& game, const formats::Rgba& frame, float strength) {
    const std::string picture = game.shown_picture();
    const BridgeShot shot = bridge_shot(picture);
    const int alert = picture.empty() || shot != BridgeShot::None ? game.bridge_alert() : -1;
    const uint32_t now = game.clock_ms();
    const double room = alert < 0 ? 1 : alert == 0 ? .1 : alert == 1 ? .32 : .72, red = alert == 0 ? 1 : 0;
    // bridge newly in the picture or clock jumped: straight into the final state, otherwise cross fade in about a second
    const double dt = double(now - last_), k = !shown_ || dt > 1000 ? 1 : 1 - std::exp(-dt / 350);
    room_ += (room - room_) * k;
    red_ += (red - red_) * k;
    last_ = now;
    shown_ = alert >= 0;
    Ambience a;
    if (alert < 0 || strength <= 0) return a;
    a.room = float(std::max(.1, 1 - (1 - room_) * strength));
    const int overlay = game.bridge_screen();
    a.film = shot != BridgeShot::None;
    if (!a.film) a.screens = screens_of(overlay);
    // displays: at yellow only a little darker; weaker at the stations so that blue and yellow keep their colour
    const double share = a.film ? .3 : overlay == 0 || overlay == 8 ? 1 : .45;
    a.tone = float(std::min(1.0, (red_ + (1 - red_) * (1 - room_) * .4) * strength) * share);
    const float dim = float((1 - room_) * strength), lamp = float(red_ * strength * 1.1 * alert_pulse(now) * (shot > BridgeShot::Viewer ? 1.4 : 1));   // crew films were shot darker
    a.tone_red = float(lamp * share * .8);
    if (overlay == 9) a.tone = a.tone_red = 0;   // the menu stays fully readable
    if (lamp > .001f) {   // alarm lamps: left and right at the top beside the picture, one below in front of the console
        const std::array<float, 3> c{1.5f * lamp, .1f * lamp, .045f * lamp};
        a.lamps.push_back({{-30, 60, -30, 200}, 120, 260, c});
        a.lamps.push_back({{670, 60, 670, 200}, 120, 260, c});
        a.lamps.push_back({{240, 500, 400, 500}, 90, 170, {.8f * lamp, .05f * lamp, .02f * lamp}});
    }
    if (shot == BridgeShot::Viewer) {   // main viewer: casts the mean colour of its picture onto its frame
        a.screens = {{16, 123, 624, 338}};
        a.pillow = 5;
        a.tone = a.tone_red = 0;
        std::array<double, 3> sum{};
        int n = 0;
        if (frame.width >= 640 && frame.height >= 480)
            for (int y = 130; y < 330; y += 8) for (int x = 24; x < 616; x += 8, ++n)
                for (size_t c = 0; c < 3; ++c) sum[c] += frame.data[(size_t(y) * size_t(frame.width) + size_t(x)) * 4 + c] / 255.0;
        for (size_t c = 0; c < 3 && n; ++c) viewer_[c] += (sum[c] / n - viewer_[c]) * (k < 1 ? .15 : 1);
        a.lamps.push_back({{40, 150, 600, 310}, 26, 34, {float(2.2 * viewer_[0]) * dim, float(2.2 * viewer_[1]) * dim, float(2.2 * viewer_[2]) * dim}});
        return a;
    }
    const std::array<float, 3> blue{.2f * dim, .35f * dim, .65f * dim}, amber{.7f * dim, .5f * dim, .12f * dim}, white{.4f * dim, .5f * dim, .7f * dim};
    switch (shot) {   // displays and keys of the station, position in the film (640 × 360 from y = 60)
    case BridgeShot::Science: a.lamps.insert(a.lamps.end(), {{{260, 108, 570, 155}, 24, 34, blue}, {{490, 220, 585, 275}, 20, 34, amber}, {{365, 290, 545, 315}, 20, 30, amber}}); return a;
    case BridgeShot::Comm: a.lamps.insert(a.lamps.end(), {{{80, 115, 375, 170}, 24, 34, blue}, {{70, 230, 320, 280}, 24, 34, blue}, {{55, 312, 200, 332}, 20, 28, white}}); return a;
    case BridgeShot::Engineering: a.lamps.insert(a.lamps.end(), {{{230, 112, 525, 160}, 24, 34, blue}, {{215, 210, 475, 260}, 24, 34, blue}, {{130, 285, 580, 300}, 20, 26, white}}); return a;
    case BridgeShot::Captain:   // monitors beside the captain: nobody in front, so fixed areas
        a.screens = {{-20, 161, 112, 253}, {528, 161, 660, 253}, {-20, 330, 112, 440}, {528, 330, 660, 440}};
        for (const auto& b : a.screens) a.lamps.push_back({b, 24, 36, blue});
        return a;
    default: break;
    }
    if (overlay == 0) {   // radar, keys of the console, main viewer
        a.lamps.push_back({{235, 365, 405, 460}, 22, 34, {.12f * dim, 1.0f * dim, .2f * dim}});
        a.lamps.push_back({{365, 286, 520, 304}, 20, 30, {.4f * dim, .62f * dim, .6f * dim}});
        a.lamps.push_back({{60, 60, 580, 220}, 40, 50, {.25f * dim, .35f * dim, .55f * dim}});
    } else for (const auto& b : a.screens) a.lamps.push_back({b, 14, 26, {.12f * dim, .25f * dim, .5f * dim}});
    return a;
}

} // namespace sfa::remaster
