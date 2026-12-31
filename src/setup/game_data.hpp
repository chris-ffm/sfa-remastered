#pragma once
// Set up the game data: from CD images or folders into the data folder of the port (base/cd1-data, base/cd1-music, base/cd-movies, base/cd6-data).
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace sfa::setup {

constexpr int kDiscs = 6;        // five of the game and the expansion "Chekov's Lost Missions", which is optional
constexpr int kExpansion = 5;    // index of the expansion

struct DataState {
    bool core = false;                    // scripts, ships, images: the game does not start without them
    std::array<bool, kDiscs> disc{};      // completely set up
    std::vector<std::string> languages;   // suffixes of the string tables ("ge")
};
DataState data_state(const std::string& base);

struct ImportProgress {
    std::atomic<uint64_t> done{0}, total{0};
    std::atomic<bool> cancel{false};
};
enum class ImportError { None, Unreadable, NotTheGame, NoSpace, WriteFailed, Cancelled };
struct ImportResult { ImportError error = ImportError::None; std::string file, detail; std::array<bool, kDiscs> disc{}; bool linked = false; };

// Films and voices of an installed game (GOG) are not copied: the port remembers its folder (base/linked-media.txt) and reads them there. Files in
// base/cd-movies come first. Return: the folder in UTF-8, empty without a link
std::string linked_media(const std::string& base);

// Existing files of the same size stay. A cancelled import counts as not set up and can be repeated.
ImportResult import_data(const std::vector<std::string>& paths, const std::string& base, ImportProgress& progress);

// The imported data: whether there is any, and delete it (only these folders; saved games, settings and ship models stay). Return: the folder that
// could not be deleted, otherwise empty
bool has_data(const std::string& base);
std::string remove_data(const std::string& base);

// the user's folder for game data, saved games and settings
std::string user_dir();
std::string user_dir(const char* home, const char* xdg_data, const char* appdata, char system);   // system: 'm' macOS, 'w' Windows, 'l' Linux

// Simple settings file "key = value" (also options.cfg of the game); other lines stay unchanged
std::string read_setting(const std::string& file, const std::string& key);
bool write_setting(const std::string& file, const std::string& key, const std::string& value);

} // namespace sfa::setup
