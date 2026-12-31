// Launcher: settings (apps/launcher) and PNG reader for the embedded pictures
#include "formats/image.hpp"
#include "launcher.hpp"
#include "setup/game_data.hpp"
#include "test.hpp"

#include <filesystem>

using namespace sfa;

TEST("Launcher: saving settings, invalid size falls back to the default") {
    const std::string dir = (std::filesystem::temp_directory_path() / "sfa_launcher_test").string();
    std::filesystem::remove_all(dir);
    CHECK(launcher::load_choice(dir).fullscreen && launcher::load_choice(dir).width == 1280);
    launcher::Choice c;
    c.fullscreen = false; c.skip_intro = true; c.debug = true; c.width = 1600; c.height = 900;
    launcher::save_choice(dir, c);
    const launcher::Choice r = launcher::load_choice(dir);
    CHECK(!r.fullscreen && r.skip_intro && r.debug && r.width == 1600 && r.height == 900);
    setup::write_setting(dir + "/launcher.cfg", "size", "5x900000");
    CHECK(launcher::load_choice(dir).width == 1280);
    std::filesystem::remove_all(dir);
}

TEST("Launcher: volume keeps the ratio of music and effects") {
    const std::string dir = (std::filesystem::temp_directory_path() / "sfa_launcher_test").string(), file = dir + "/options.cfg";
    std::filesystem::remove_all(dir);
    CHECK(launcher::load_volume(dir) == 100);
    setup::write_setting(file, "musicvolume", "8000");
    setup::write_setting(file, "efxvolume", "16000");
    launcher::save_volume(dir, 100);
    CHECK(setup::read_setting(file, "efxvolume") == "32767" && setup::read_setting(file, "musicvolume") == "16384");
    launcher::save_volume(dir, 0);
    CHECK(launcher::load_volume(dir) == 0);
    launcher::save_volume(dir, 50);   // from silence: both equal
    CHECK(launcher::load_volume(dir) == 50 && setup::read_setting(file, "musicvolume") == setup::read_setting(file, "efxvolume"));
    std::filesystem::remove_all(dir);
}

TEST("Reading PNG: there and back, own pictures with row filters, damaged data") {
    formats::Rgba img{3, 2, {}};
    for (int i = 0; i < 24; ++i) img.data.push_back(uint8_t(i * 11));
    std::vector<uint8_t> png = formats::write_png(img);
    CHECK(formats::read_png(png).data == img.data);
    png.resize(png.size() - 30);
    CHECK_THROWS(formats::read_png(png), formats::FormatError);
    CHECK_THROWS(formats::read_png({}), formats::FormatError);
    if (!std::filesystem::exists("packaging/icon/plain-256.png")) SKIP("not started in the repo");
    const formats::Rgba icon = formats::read_png(formats::read_file("packaging/icon/plain-256.png"));
    CHECK(icon.width == 256 && icon.data.size() == 256 * 256 * 4);
    CHECK(icon.data[3] == 0);                                  // corner transparent
    CHECK(icon.data[(128 * 256 + 160) * 4 + 3] == 255);        // centre opaque
}
