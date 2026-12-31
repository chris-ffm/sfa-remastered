// Sound collection: reads the text format, sounds.sfx is embedded
#include "fields.hpp"
#include "sfxsynth.hpp"

#include <algorithm>
#include <utility>

namespace sfxsynth {
namespace {

constexpr unsigned char kBuiltIn[] = {
#include "sounds_sfx.inc"
};

template <class T> double* field(T& object, const std::vector<std::pair<std::string_view, double T::*>>& list, const std::string& key) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const auto& f) { return f.first == key; });
    return it == list.end() ? nullptr : &(object.*(it->second));
}

bool parse(std::string_view text, Bank& bank, std::string& err) {
    static const std::vector<std::pair<std::string_view, double Sound::*>> kSound = {
        {"seconds", &Sound::seconds}, {"attack", &Sound::attack}, {"release", &Sound::release}, {"drive", &Sound::drive}, {"level", &Sound::level}};
    static const std::vector<std::pair<std::string_view, double Layer::*>> kLayer = {
        {"gain", &Layer::gain}, {"echo_ms", &Layer::echo_ms}, {"echo_feedback", &Layer::echo_feedback}, {"echo_mix", &Layer::echo_mix}, {"decay", &Layer::decay},
        {"punch", &Layer::punch}, {"punch_decay", &Layer::punch_decay}, {"in_from", &Layer::in_from}, {"in_to", &Layer::in_to}, {"out_from", &Layer::out_from},
        {"out_to", &Layer::out_to}, {"glide", &Layer::glide}};
    Sound* sound = nullptr;
    Layer* layer = nullptr;
    return read_fields(text, err, [&](const Fields& f) {
        if (f.key == "sound") { sound = &(bank[f.word()] = Sound()); layer = nullptr; return; }
        if (!sound) throw std::runtime_error("first \"sound NAME\", then " + f.key);
        if (f.key == "layer") { layer = &sound->layers.emplace_back(); return; }
        if (!layer) {
            if (f.key == "seed") sound->seed = uint32_t(std::clamp(f.number(), 1.0, 4294967295.0));
            else if (double* v = field(*sound, kSound, f.key)) *v = f.number();
            else throw std::runtime_error("unknown field " + f.key + " (does it belong to a layer? then \"layer\" is missing)");
            return;
        }
        if (f.key == "band") { const auto n = f.numbers(3); layer->bands.push_back({n[0], n[1], n[2]}); }
        else if (f.key == "independent") layer->independent = f.number() != 0;
        else if (double* v = field(*layer, kLayer, f.key)) *v = f.number();
        else throw std::runtime_error("unknown field " + f.key);
    });
}

Bank& bank() {
    static Bank b = [] { Bank x; std::string err; parse({reinterpret_cast<const char*>(kBuiltIn), sizeof kBuiltIn}, x, err); return x; }();
    return b;
}

} // namespace

const Bank& sounds() { return bank(); }

const Sound* find(std::string_view name) {
    const auto it = bank().find(name);
    return it == bank().end() ? nullptr : &it->second;
}

bool load(std::string_view text, std::string& err) {
    Bank b = bank();
    if (!parse(text, b, err)) return false;
    bank() = std::move(b);
    return true;
}

} // namespace sfxsynth
