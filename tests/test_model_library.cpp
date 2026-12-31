// Import of foreign ship models (Remaster/game/model_library): everything from self generated files
#include "test.hpp"

#include "Remaster/game/foreign_model.hpp"
#include "Remaster/game/model_library.hpp"
#include "Remaster/game/weapon_sounds.hpp"
#include "Remaster/game/zip.hpp"
#include "formats/image.hpp"

#include <zlib.h>

#include <cstring>
#include <cmath>
#include <filesystem>

using namespace sfa;
using namespace sfa::remaster;
namespace fs = std::filesystem;

namespace {

struct Bytes {
    std::vector<uint8_t> d;
    void u8(int v) { d.push_back(uint8_t(v)); }
    void u16(uint32_t v) { u8(int(v & 255)); u8(int(v >> 8 & 255)); }
    void u32(uint32_t v) { u16(v & 0xffff); u16(v >> 16); }
    void f32(float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(u); }
    void raw(const std::string& s) { d.insert(d.end(), s.begin(), s.end()); }
    void str(const std::string& s) { u32(uint32_t(s.size())); raw(s); }
};

std::vector<uint8_t> nif(const std::string& texture) {   // one triangle, 2 × 4 units in the plane x/y
    Bytes b;
    b.raw("NetImmerse File Format, Version 3.1\nAll Rights Reserved\n");
    b.str("Top Level Object");
    b.str("NiTriShape"); b.u32(1);
    b.str("hull"); b.u32(0); b.u32(0); b.u16(0);
    for (float v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 0.f}) b.f32(v);
    b.u32(1); b.u32(2);        // property
    b.u32(0); b.u32(4);        // no bounding volume, mesh data
    b.str("NiTextureProperty"); b.u32(2); b.str(""); b.u32(0); b.u32(0); b.u16(0); b.u32(3);
    b.str("NiImage"); b.u32(3); b.u8(1); b.str(texture); b.u32(0); b.f32(0);
    b.str("NiMultiTextureProperty"); b.u32(5); b.str(""); b.u32(0); b.u32(0); b.u16(0);   // additional positions and lamps are skipped
    b.u32(5); b.u32(77); for (uint32_t v : {9u, 3u, 2u, 1u}) b.u32(v);
    b.u16(0); b.u16(0xfffe); b.u16(0x101); for (int i = 0; i < 4; ++i) b.u32(0);
    b.str("NiDirectionalLight"); b.u32(6); b.str("Light"); b.u32(0); b.u32(0); b.u16(4);
    for (int i = 0; i < 16; ++i) b.f32(0);
    b.u32(0); b.u32(0); b.u32(1); b.u32(1); for (int i = 0; i < 10; ++i) b.f32(1);
    b.str("NiTriShapeData"); b.u32(4); b.u16(3);
    b.u32(1); for (float v : {0.f, 0.f, 0.f, 2.f, 0.f, 0.f, 0.f, 4.f, 0.f}) b.f32(v);
    b.u32(0); for (int i = 0; i < 4; ++i) b.f32(0);
    b.u32(0); b.u16(1); b.u32(1); for (float v : {0.f, 0.f, 1.f, 0.f, 0.f, 1.f}) b.f32(v);
    b.u16(1); b.u32(3); b.u16(0); b.u16(1); b.u16(2); b.u16(0);
    b.str("End Of File");
    return b.d;
}

std::vector<uint8_t> big_tga(int marks, int base = 40) {   // 200 × 200, light mask in column 0, the first marks points coloured differently
    Bytes b;
    for (int v : {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 200, 0, 200, 0, 32, 8}) b.u8(v);
    for (int i = 0; i < 200 * 200; ++i) { for (int k = 0; k < 3; ++k) b.u8(i < marks ? 250 : base); b.u8(i % 200 ? 0 : 255); }
    return b.d;
}

std::vector<uint8_t> tga(int alpha) {   // 2 × 1 points: alpha 0 and alpha
    Bytes b;
    for (int v : {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 32, 8, 10, 20, 30, 0, 10, 20, 30, alpha}) b.u8(v);
    return b.d;
}

using Files = std::vector<std::pair<std::string, std::vector<uint8_t>>>;
std::vector<uint8_t> zip(const Files& files) {   // ungepackt
    Bytes b, dir;
    for (const auto& [name, data] : files) {
        const uint32_t at = uint32_t(b.d.size()), crc = uint32_t(crc32(0, data.data(), uInt(data.size()))), n = uint32_t(data.size());
        for (Bytes* o : {&b, &dir}) {
            o->u32(o == &b ? 0x04034b50 : 0x02014b50);
            if (o == &dir) o->u16(20);
            o->u16(20); o->u16(0); o->u16(0); o->u32(0); o->u32(crc); o->u32(n); o->u32(n); o->u16(uint32_t(name.size())); o->u16(0);
            if (o == &dir) { o->u16(0); o->u16(0); o->u16(0); o->u32(0); o->u32(at); }
            o->raw(name);
        }
        b.d.insert(b.d.end(), data.begin(), data.end());
    }
    const uint32_t at = uint32_t(b.d.size());
    b.d.insert(b.d.end(), dir.d.begin(), dir.d.end());
    b.u32(0x06054b50); b.u16(0); b.u16(0); b.u16(uint32_t(files.size())); b.u16(uint32_t(files.size())); b.u32(uint32_t(dir.d.size())); b.u32(at); b.u16(0);
    return b.d;
}

struct Folder {
    fs::path path = fs::temp_directory_path() / "sfa-test-models";
    Folder() { fs::remove_all(path); fs::create_directories(path); }
    ~Folder() { std::error_code ec; fs::remove_all(path, ec); }
    std::string file(const std::string& name, const std::vector<uint8_t>& data) const { const std::string p = (path / name).string(); formats::write_file(p, data); return p; }
    std::string dir() const { return (path / "models").string(); }
};

} // namespace

TEST("Model library: a ZIP with an own model is taken over, assigned and found again after the restart") {
    Folder f;
    const std::string z = f.file("connie.zip", zip({{"data/Models/Ships/Connie/Enterprise.nif", nif("Hull_glow.tga")}, {"data/Models/Ships/Connie/High/hull_glow.TGA", tga(200)}, {"data/Models/Ships/Connie/High/hull_spec.tga", tga(100)}, {"Readme.txt", {'h', 'i'}}}));
    ModelLibrary lib;
    lib.open(f.dir());
    CHECK(lib.models().empty() && !fs::exists(f.dir()));
    const ImportReport r = lib.import(z);
    CHECK(r.error == ModelError::None && r.taken() == 1);
    CHECK(r.assigned.size() == 1 && r.assigned[0].first == "ent");
    CHECK(fs::exists(fs::path(f.dir()) / "connie" / "Readme.txt"));
    CHECK(fs::exists(fs::path(f.dir()) / "connie" / "Connie" / "hull_specular.tga"));   // also as \"_spec\" in the archive
    ModelLibrary again;
    again.open(f.dir());
    CHECK(again.assigned("ent") && again.assigned("ent")->name == "Enterprise");
    const ForeignModel m = load_foreign_model(again.files().at("ent"));
    CHECK(m.missing.empty());
    CHECK(m.hi[0] - m.lo[0] == 2.f && m.hi[2] - m.lo[2] == 4.f);   // BC y (forward) → z
    again.assign("ent", "");                                       // back to the original
    lib.open(f.dir());
    CHECK(!lib.assigned("ent") && lib.files().empty() && lib.models().size() == 1);
}

TEST("Model library: without light mask, with a missing texture, without NIF and without ZIP is rejected") {
    Folder f;
    ModelLibrary lib;
    lib.open(f.dir());
    auto one = [&](const Files& files) { return lib.import(f.file("a.zip", zip(files))); };
    ImportReport r = one({{"s/a.nif", nif("hull.tga")}, {"s/hull.tga", tga(200)}});
    CHECK(r.items.size() == 1 && r.items[0].error == ModelError::NoGlow);
    r = one({{"s/a.nif", nif("hull_glow.tga")}, {"s/hull_glow.tga", tga(0)}});   // mask dark everywhere
    CHECK(r.items.size() == 1 && r.items[0].error == ModelError::NoGlow);
    r = one({{"s/a.nif", nif("hull_glow.tga")}});
    CHECK(r.items.size() == 1 && r.items[0].error == ModelError::MissingTexture && r.items[0].detail == "hull_glow.tga");
    r = one({{"s/a.nif", {1, 2, 3}}});
    CHECK(r.items.size() == 1 && r.items[0].error == ModelError::Unreadable);
    CHECK(one({{"a.3ds", {1, 2, 3}}}).error == ModelError::NoModel);
    CHECK(lib.import(f.file("b.zip", {1, 2, 3})).error == ModelError::NotArchive);
    CHECK(lib.models().empty() && !fs::exists(f.dir()));
}

TEST("Model library: paths in the archive do not lead out of the folder") {
    Folder f;
    ModelLibrary lib;
    lib.open(f.dir());
    const ImportReport r = lib.import(f.file("x.zip", zip({{"../../../evil/../x.nif", nif("hull_glow.tga")}, {"../../../evil/../hull_glow.tga", tga(200)}, {"../../note.txt", {'h', 'i'}}})));
    CHECK(r.taken() == 1);
    size_t outside = 0;
    for (const auto& e : fs::recursive_directory_iterator(f.path)) outside += e.is_regular_file() && e.path().string().rfind(f.dir(), 0) != 0;
    CHECK(outside == 1);   // only the ZIP itself
}

TEST("ZIP reader: damaged content shows up by the checksum") {
    auto z = zip({{"a.txt", {'a', 'b', 'c'}}});
    const auto dir = read_zip_directory(z);
    CHECK(dir.size() == 1 && read_zip_entry(z, dir[0]).size() == 3);
    z[30 + 5] ^= 1;   // first data byte
    CHECK_THROWS(read_zip_entry(z, dir[0]), formats::FormatError);
}

TEST("Model library: names assign to the right ship") {
    auto m = [](const char* name, const char* pack) { return ModelLibrary::Model{"", name, pack}; };
    CHECK(model_match("ent", m("EnterpriseA", "x")) > 0);
    CHECK(model_match("rom1", m("Romulan Bird of Prey", "x")) > 0 && model_match("bop", m("Romulan Bird of Prey", "x")) == 0);
    CHECK(model_match("bop", m("BRel", "x")) > 0);
    CHECK(model_match("rom1", m("TOSROMBOP", "tos-romulan-bop")) > 0 && model_match("bop", m("TOSROMBOP", "tos-romulan-bop")) == 0);
    CHECK(model_match("ent", m("SFPEnterpriseB", "x")) == 0 && model_match("exc", m("SFPExcelsior", "x")) > model_match("exc", m("SFPEnterpriseB", "x")));
    CHECK(model_match("exc", m("SFPExcelcior", "x")) > model_match("exc", m("SFPExcelsior", "x")));   // P$YCH0 package: the film version is misspelt
    CHECK(model_match("fshu", m("gal05", "type03_shuttle_trek_v_v2")) > model_match("fshu", m("cop03", "type03_shuttle_trek_v_v2")));   // the shuttle in the original carries the 5 of the Galileo
    CHECK(model_match("ent", m("ReliantB", "RefitConniePack")) == 0 && model_match("rel", m("ReliantB", "RefitConniePack")) > 0);
}

TEST("Model library: textures with a different id become markings, the ship name decides the proposal") {
    Folder f;
    ModelLibrary lib;
    lib.open(f.dir());
    const ImportReport r = lib.import(f.file("ob.zip", zip({{"o/Oberth.nif", nif("hu_glow.tga")}, {"o/High/hu_glow.tga", big_tga(0)}, {"o/High/Grissom_glow.tga", big_tga(900)},
                                                            {"o/High/other_glow.tga", big_tga(0, 90)}})));   // completely different texture: no marking
    CHECK(r.taken() == 1 && lib.models().size() == 2);
    CHECK(r.assigned.size() == 1 && r.assigned[0].second == "Oberth (Grissom)");
    CHECK(lib.models_for("gris").size() == 2 && lib.models_for("ent").size() == 1);   // markings only with fitting ships
    const auto file = lib.files().at("gris");
    const size_t at = (199 * 200 + 100) * 4;   // TGA counts the lines from the bottom
    CHECK(load_foreign_model(file).textures.at(0).image.data[at] != load_foreign_model(file.substr(0, file.rfind('|'))).textures.at(0).image.data[at]);
}

TEST("Model library: a package without models provides weapon sounds, converted to the mixer") {
    auto wav = [](uint32_t rate, int value, int count) {
        Bytes b;
        b.raw("RIFF"); b.u32(uint32_t(36 + count * 2)); b.raw("WAVEfmt "); b.u32(16); b.u16(1); b.u16(1); b.u32(rate); b.u32(rate * 2); b.u16(2); b.u16(16);
        b.raw("data"); b.u32(uint32_t(count * 2));
        for (int i = 0; i < count; ++i) b.u16(uint32_t(value) & 0xffff);
        return b.d;
    };
    const formats::Pcm p = read_wav(wav(44100, -500, 4410));
    CHECK(p.rate == 22050 && p.samples.size() == 2205 && p.samples[1000] == -500);
    CHECK(weapon_of_file("TMPPhaser.WAV") == "phaser" && weapon_of_file("KlingonDisruptor.wav") == "disruptor" && weapon_of_file("photon.tga").empty());
    Folder f;
    ModelLibrary lib;
    lib.open(f.dir());
    const ImportReport r = lib.import(f.file("w.zip", zip({{"sfx/Weapons/TMPPhaser.wav", wav(22050, 100, 500)}, {"sfx/Weapons/Broken Photon.wav", {1, 2, 3}}, {"readme.txt", {'h', 'i'}}})));
    CHECK(r.error == ModelError::None && r.sounds == std::vector<std::string>{"phaser"} && lib.models().empty());
    CHECK(fs::exists(f.path / "models/weapon-sounds/phaser.wav") && fs::exists(f.path / "models/weapon-sounds/w readme.txt"));
    WeaponSounds s;
    s.open(lib.sound_dir());
    CHECK(s.imported() == 1);
    for (const char* w : {"phaser", "disruptor", "photon", "plasma"}) {   // computed sounds: equal every time, without a click at the edge
        const formats::Pcm a = synth_weapon(w);
        double sum = 0;
        for (int16_t v : a.samples) sum += std::abs(double(v));
        CHECK(sum / double(a.samples.size()) > 700);
        CHECK(a.samples.size() > 10000 && a.samples == synth_weapon(w).samples && std::abs(a.samples.front()) < 600 && std::abs(a.samples.back()) < 600);
    }
    CHECK(synth_weapon("unknown").samples.empty());
    CHECK(lib.import(f.file("n.zip", zip({{"readme.txt", {'h', 'i'}}}))).error == ModelError::NoModel);
}

TEST("Weapon sounds: Gorn and Venturi play their CD sounds, without the files the original sound stays (only with game data)") {
    if (!fs::exists("gamefiles/cd1-data/SOUNDS/GBMFIRE.ACM")) throw test::Skipped{"no game data"};
    Folder f;
    fs::create_directory(f.path / "SOUNDS");
    fs::copy_file("gamefiles/cd1-data/FONT3.AAF", f.path / "FONT3.AAF");   // every start needs
    for (const char* n : {"PHASER.ACM", "PHOTON.ACM"}) fs::copy_file(std::string("gamefiles/cd1-data/SOUNDS/") + n, f.path / "SOUNDS" / n);
    for (const bool complete : {true, false}) {
        engine::Engine e(complete ? "gamefiles/cd1-data" : f.path.string());
        auto& ships = const_cast<std::remove_cvref_t<decltype(e.ships())>&>(e.ships());   // one ship is enough, a mission is not needed
        ships.emplace_back();
        auto& def = ships.back().def;
        def.primary_name = "Phasers";
        def.secondary_name = "Photons";
        WeaponSounds s;
        s.open(f.dir());
        for (const auto& [ship_id, id] : {std::pair{"GRNL", "gorn"}, {"VENM", "venturi"}}) {
            def.id = ship_id;
            for (const char* w : {"phaser", "photon"}) {
                CHECK(e.play_sound(w, 0.5f));
                auto played = e.take_sounds();
                if (played.size() != 1) { CHECK(false); return; }
                auto& p = played[0];
                p.ship = 0;
                const auto before = p.pcm;
                s.replace(p, e);
                CHECK((p.pcm != before) == complete && p.volume == 0.5f && p.name == (complete ? std::string(w) + "-" + id + "-remaster" : w));
            }
        }
    }
}

TEST("Phaser points: the weapon file of the mod is read on import, the fitting bank covers the target") {
    auto bank = [](const std::string& n, const char* pos, const char* fwd, const char* up, const char* width, const char* height) {
        return n + " = App.PhaserProperty_Create(\"" + n + "\")\n" + n + ".SetPosition(" + pos + ")\n" + n + "Forward = App.TGPoint3()\n" + n + "Forward.SetXYZ(" + fwd + ")\n" +
               n + "Up.SetXYZ(" + up + ")\n" + n + ".SetArcWidthAngles(" + width + ")\n" + n + ".SetArcHeightAngles(" + height + ")\n";
    };
    const std::string wide = "-0.785398, 0.785398", above = "-0.0349, 1.5708";
    const std::string py = bank("FrontA", "0.1, 0.8, 0.2", "0.0, 1.0, 0.0", "0.0, 0.0, 1.0", wide.c_str(), above.c_str()) +
                           bank("FrontB", "-0.1, 0.8, 0.2", "0.0, 1.0, 0.0", "0.0, 0.0, 1.0", wide.c_str(), above.c_str()) +
                           bank("Right", "0.3, 0.4, 0.2", "1.0, 0.0, 0.0", "0.0, 0.0, 1.0", wide.c_str(), above.c_str()) +
                           bank("RightLow", "0.3, 0.4, 0.0", "1.0, 0.0, 0.0", "0.0, 0.0, -1.0", "-0.785398, 0.174533", "0.0349, 1.5708");
    const std::string ship = "kShipStats = {\"FilenameHigh\": \"data/Models/Miranda.nif\", \"HardpointFile\": \"MirHP\"}";
    Folder f;
    ModelLibrary lib;
    lib.open(f.dir());
    const ImportReport r = lib.import(f.file("m.zip", zip({{"data/Models/Miranda.nif", nif("hull_glow.tga")}, {"data/Models/hull_glow.tga", tga(200)},
        {"scripts/ships/Miranda.py", {ship.begin(), ship.end()}}, {"scripts/ships/Hardpoints/MirHP.py", {py.begin(), py.end()}}})));
    CHECK(r.taken() == 1);
    const auto set = read_mounts(lib.path(lib.models().at(0).file));
    CHECK(set.mounts.size() == 4);
    if (set.mounts.size() != 4) return;
    CHECK(std::abs(set.mounts[2].pos[0] - 30) < 1e-6 && std::abs(set.mounts[2].pos[1] - 20) < 1e-6 && std::abs(set.mounts[2].pos[2] - 40) < 1e-6);   // right, up, front
    auto pick = [&](double az, double el, unsigned turn = 0, bool fore = true) {
        const double k = 3.14159265358979 / 180;
        return sfa::game::pick_mount(set, {std::sin(az * k) * std::cos(el * k), std::sin(el * k), std::cos(az * k) * std::cos(el * k)}, 60, fore, turn);
    };
    CHECK(pick(0, 5, 0) == 0 && pick(0, 5, 1) == 1 && pick(0, 5, 2) == 0);   // pair alternating
    CHECK(pick(40, 5) == 0 && pick(50, 5) == 2 && pick(50, -10) == 3);
    CHECK(pick(65, 5) == -1 && pick(-50, 5) == -1 && pick(180, 5, 0, false) == -1);
}
