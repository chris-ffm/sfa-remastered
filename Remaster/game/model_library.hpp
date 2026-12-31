#pragma once
// Library of foreign ship models: the player fetches mods for Bridge Commander themselves and chooses the ZIP (or the unpacked folder) in the
// launcher. Only models of the mod authors in the game format (*.nif) with all textures and at least one glow mask are taken over;
// files of the original game are recognised by the import by their checksums. Textures that differ from that of the model only in details
// (name and registry on the hull) are added as labellings. Storage: <folder>/<package>/<model folder>/ including readme files,
// the assignment ship folder → model is in <folder>/assign.cfg.
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sfa::remaster {

enum class ModelError { None, NotArchive, NoModel, Unreadable, Stock, MissingTexture, NoGlow };

struct ImportReport {
    struct Item { std::string model; ModelError error = ModelError::None; std::string detail; };
    ModelError error = ModelError::None;    // whole archive
    std::vector<Item> items;                // per model
    std::vector<std::pair<std::string, std::string>> assigned;   // newly assigned: ship folder, model name
    std::vector<std::string> sounds;        // weapon package without models: sounds taken over (weapons, see weapon_sounds.hpp)
    int taken() const;
};

class ModelLibrary {
public:
    struct Model { std::string file, name, pack, skin = {}; };   // file: path below the folder, with "/", including "|labelling"

    void open(const std::string& dir);                // read stock and assignment; the folder is only created on import
    ImportReport import(const std::string& path);
    const std::vector<Model>& models() const { return models_; }
    std::vector<const Model*> models_for(const std::string& ship) const;   // all, matching ones first; labellings only for matching ships
    const Model* assigned(const std::string& ship) const;
    void assign(const std::string& ship, const std::string& file);         // empty = original; saves
    std::map<std::string, std::string> files() const;                      // ship folder → full path
    std::string path(const std::string& file) const { return dir_ + "/" + file; }
    std::string sound_dir() const { return dir_ + "/weapon-sounds"; }
    int revision() const { return revision_; }                             // counts on every change

private:
    void scan();
    void save() const;
    std::string dir_;
    std::vector<Model> models_;
    std::map<std::string, std::string> assign_;
    int revision_ = 0;
};

// does the name of a model (or its package) fit a ship? 0 = no, otherwise the larger the better
int model_match(const std::string& ship, const ModelLibrary::Model& m);

} // namespace sfa::remaster
