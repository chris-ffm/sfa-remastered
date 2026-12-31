#pragma once
// Line format of sounds.sfx and weapons.wfx: "field value [value …]", # starts a comment, indentation does not count. Numbers with a dot.
#include <cstddef>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sfxsynth {

struct Fields {
    std::string key;
    std::vector<std::string> values;

    const std::string& word() const { if (values.size() != 1) throw std::runtime_error(key + " needs exactly one value"); return values[0]; }
    std::vector<double> numbers(size_t count) const {
        if (values.size() != count) throw std::runtime_error(key + " needs " + std::to_string(count) + (count == 1 ? " number" : " numbers"));
        std::vector<double> out;
        for (const auto& v : values) {
            std::istringstream in(v);   // from_chars for floating point numbers is missing in older Apple libraries
            in.imbue(std::locale::classic());
            double d = 0;
            if (!(in >> d) || !in.eof()) throw std::runtime_error("not a number: " + v);
            out.push_back(d);
        }
        return out;
    }
    double number() const { return numbers(1)[0]; }
};

// calls use for every line with content; exceptions from it become "line n: reason" in err
template <class Use> bool read_fields(std::string_view text, std::string& err, Use use) {
    std::istringstream in{std::string(text)};
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        std::istringstream words(line.substr(0, line.find('#')));
        Fields f;
        if (!(words >> f.key)) continue;
        for (std::string v; words >> v;) f.values.push_back(v);
        try { use(f); } catch (const std::runtime_error& e) { err = "line " + std::to_string(n) + ": " + e.what(); return false; }
    }
    return true;
}

} // namespace sfxsynth
