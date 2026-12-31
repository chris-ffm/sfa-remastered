#include "settings.hpp"

namespace sfa::remaster {
namespace {
using engine::PortText;

struct Entry { const char* key; PortText name; float Settings::*strength; };   // strength = nullptr: choice only
constexpr Entry kOptions[] = {
    {engine::kDisplayLanguage, PortText::DisplayLanguage, nullptr},   // evaluated by the engine
    {"year", PortText::DisplayYear, nullptr},
    {"filter", PortText::DisplayFilter, &Settings::filter},
    {"console", PortText::DisplayConsole, &Settings::console},
    {"alert", PortText::DisplayAlert, &Settings::alert},
    {"film", PortText::DisplayFilm, &Settings::film},
    {"glow", PortText::DisplayGlow, &Settings::glow},
    {"nebula", PortText::DisplayNebula, &Settings::nebula},
    {"milkyway", PortText::DisplayMilkyWay, &Settings::milky_way},
    {"smoothing", PortText::DisplaySmoothing, nullptr},
    {"rounded", PortText::DisplayRounded, nullptr},
    {"bcmodels", PortText::DisplayForeign, nullptr},
    {"weaponsounds", PortText::DisplaySounds, nullptr},
    {"sidebanks", PortText::DisplaySideBanks, nullptr},   // interferes with the combat rules, therefore off by default
};
} // namespace

std::vector<engine::DisplayOption> default_options() {
    std::vector<engine::DisplayOption> out;
    for (const Entry& e : kOptions) out.push_back({e.key, e.name, {PortText::ChoiceOff, PortText::ChoiceOn}, 1, e.strength ? 100 : -1});
    for (engine::DisplayOption& o : out) {
        if (o.key == engine::kDisplayLanguage) {
            o.choices = {PortText::ChoiceAuto, PortText::ChoiceEnglish, PortText::ChoiceFrench, PortText::ChoiceGerman, PortText::ChoiceItalian, PortText::ChoiceSpanish};
            o.choice = 0;
        }
        if (o.key == "year") { o.choices = {PortText::Choice2285, PortText::Choice2288}; o.choice = 0; }
        if (o.key == "sidebanks") o.choice = 0;
        if (o.key == "smoothing") { o.choices = {PortText::ChoiceOff, PortText::Choice2x, PortText::Choice4x}; o.choice = 2; }
    }
    return out;
}

Settings settings_from(const std::vector<engine::DisplayOption>& options) {
    Settings s;
    for (const engine::DisplayOption& o : options) {
        for (const Entry& e : kOptions)
            if (e.strength && o.key == e.key) s.*e.strength = o.choice ? float(o.amount) / 100.f : 0.f;
        if (o.key == "year") s.year = o.choice ? 2288 : 2285;
        if (o.key == "smoothing") s.samples = 2 * o.choice;
        if (o.key == "rounded") s.rounded = o.choice != 0;
        if (o.key == "weaponsounds") s.sounds = o.choice != 0;
        if (o.key == "sidebanks") s.side_banks = o.choice != 0;
        if (o.key == "bcmodels") s.foreign = o.choice != 0;
    }
    return s;
}

} // namespace sfa::remaster
