#include "launcher.hpp"

#include "engine/crash.hpp"
#include "engine/crash_report.hpp"
#include "engine/language.hpp"
#include "formats/image.hpp"
#include "setup/game_data.hpp"
#include "setup/source.hpp"

#include <RmlUi/Core.h>
#include <RmlUi_Platform_SDL.h>
#include <RmlUi_Renderer_GL3.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace sfa::launcher {

namespace fs = std::filesystem;

namespace {
constexpr int kWidth = 1200, kHeight = 760;
constexpr const char* kMail = "chris.ffm.dev@gmail.com";
constexpr const char* kProject = "https://github.com/chris-ffm/sfa-remastered";

constexpr uint8_t kRml[] = {
#include "launcher_rml.inc"
};
constexpr uint8_t kRcss[] = {
#include "launcher_rcss.inc"
};
constexpr uint8_t kStars[] = {
#include "stars_png.inc"
};
constexpr uint8_t kIcon[] = {
#include "plain_256_png.inc"
};
constexpr uint8_t kWindowIcon[] = {
#include "sfa_128_png.inc"
};
constexpr uint8_t kRegular[] = {
#include "inter_regular_ttf.inc"
};
constexpr uint8_t kSemibold[] = {
#include "inter_semibold_ttf.inc"
};
constexpr uint8_t kParts[] = {
#include "third_party_tsv.inc"
};
constexpr uint8_t kModels[] = {
#include "ship_models_tsv.inc"
};
template <size_t N> std::string text_of(const uint8_t (&d)[N]) { return {d, d + N}; }
template <size_t N> formats::Rgba png_of(const uint8_t (&d)[N]) { return formats::read_png({d, d + N}); }

void replace(std::string& s, const std::string& what, const std::string& by) {
    for (size_t p = 0; (p = s.find(what, p)) != std::string::npos; p += by.size()) s.replace(p, what.size(), by);
}

class Renderer : public RenderInterface_GL3 {
public:
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override {   // only the embedded pictures
        const bool sky = source.find("stars") != Rml::String::npos;
        formats::Rgba img = sky ? png_of(kStars) : png_of(kIcon);
        for (size_t i = 0; i < img.data.size(); i += 4)
            for (size_t c = 0; c < 3; ++c) img.data[i + c] = uint8_t(img.data[i + c] * img.data[i + 3] / 255);
        size = {img.width, img.height};
        return GenerateTexture({img.data.data(), img.data.size()}, size);
    }
};

// file dialog: depending on the system the callback comes from another thread
struct Picked {
    std::mutex mutex;
    std::vector<std::string> paths;
    bool failed = false;
};
void SDLCALL picked(void* user, const char* const* files, int) {
    const std::unique_ptr<std::shared_ptr<Picked>> p(static_cast<std::shared_ptr<Picked>*>(user));   // lives on after the window is closed
    std::lock_guard<std::mutex> lock((*p)->mutex);
    if (!files) (*p)->failed = true;
    else for (; *files; ++files) (*p)->paths.push_back(*files);
}

struct Disc { Rml::String what; bool ready = false, optional = false; };

class Launcher {
public:
    Launcher(SDL_Window* w, const Setup& s, Choice& c) : win_(w), base_(s.data_base), saves_(s.saves), log_(s.log), options_(saves_ + "/options.cfg"), choice_(c), has_remaster_(s.has_remaster), import_model_(s.import_model), model_count_(s.model_count) {}
    ~Launcher() { if (progress_) progress_->cancel = true; if (worker_.joinable()) worker_.join(); if (model_worker_.joinable()) model_worker_.join(); }

    bool open(Rml::Context* context) {
        context_ = context;
        volume_ = load_volume(saves_);
        foreign_ = std::atoi(setup::read_setting(options_, "remaster_bcmodels").c_str()) != 0 || setup::read_setting(options_, "remaster_bcmodels").empty();
        size_ = size_name(choice_.width, choice_.height);
        state_ = setup::data_state(base_);
        std::error_code ec;
        folder_ = setup::to_utf8(fs::absolute(setup::to_path(base_), ec).lexically_normal());
        gog_ = !setup::linked_media(base_).empty();
        language_ = start_language();
        if (!log_.empty()) report_ = engine::pending_crash(log_, SDL_GetUserFolder(SDL_FOLDER_HOME) ? home() : std::string());
        crash_ = report_.has_value();
        if (crash_) report_text_ = report_->body;
        if (!bind()) return false;
        load();
        return document_ != nullptr;
    }
    // false: close the window
    bool step() {
        std::vector<std::string> paths;
        bool failed = false;
        {
            std::lock_guard<std::mutex> lock(picked_->mutex);
            paths.swap(picked_->paths);
            std::swap(failed, picked_->failed);
        }
        if (failed) say("No file dialog available. Drag the images into the window.", true);
        if (!paths.empty()) {
            const bool zip = std::all_of(paths.begin(), paths.end(), [](const std::string& p) { return p.size() > 4 && Rml::StringUtilities::ToLower(p.substr(p.size() - 4)) == ".zip"; });
            if (import_model_ && (models_ || zip)) import_models(std::move(paths));   // dragged into the window
            else import(std::move(paths));
        }
        {
            std::lock_guard<std::mutex> lock(picked_models_->mutex);
            paths.swap(picked_models_->paths);
            std::swap(failed, picked_models_->failed);
        }
        if (failed) say_models("No file dialog available. Drag the files into the window.", true);
        if (!paths.empty()) import_models(std::move(paths));
        if (model_busy_ && models_finished_) {
            model_worker_.join();
            set(model_busy_, false, "model_busy");
            say_models(imported_models_.text, imported_models_.bad);
        }
        if (importing_) {
            const uint64_t total = progress_->total;
            set(percent_, total ? int(progress_->done * 100 / total) : 0, "percent");
            if (finished_) finish();
        }
        return result == Result::Unavailable;
    }
    void drop(const char* path) { std::lock_guard<std::mutex> lock(picked_->mutex); dropped_.push_back(path); }
    void drop_done() { std::lock_guard<std::mutex> lock(picked_->mutex); picked_->paths.insert(picked_->paths.end(), dropped_.begin(), dropped_.end()); dropped_.clear(); }
    void escape() { set(info_, false, "info"); set(models_, false, "models"); set(remove_, false, "remove"); }
    bool busy() const { return importing_ || model_busy_; }
    Result result = Result::Unavailable;   // as long as the window is open

private:
    template <class T> void set(T& v, T to, const char* name) { if (v != to) { v = to; model_.DirtyVariable(name); } }
    void say(const std::string& s, bool bad) { note_ = s; bad_ = bad; model_.DirtyVariable("note"); model_.DirtyVariable("bad"); }
    void say_models(const std::string& s, bool bad) { set(model_note_, s, "model_note"); set(model_bad_, bad, "model_bad"); }
    void import_models(std::vector<std::string> paths) {
        if (model_busy_ || !import_model_) return;
        set(models_, true, "models");
        set(model_busy_, true, "model_busy");
        say_models("Importing …", false);
        models_finished_ = false;
        model_worker_ = std::thread([this, list = std::move(paths)] {
            imported_models_ = {};
            for (const std::string& p : list) {
                const ModelImport r = import_model_(p);
                imported_models_.text += (imported_models_.text.empty() ? "" : "\n") + r.text;
                imported_models_.bad = imported_models_.bad || r.bad;
            }
            models_finished_ = true;
        });
    }
    static std::string size_name(int w, int h) { return std::to_string(w) + "x" + std::to_string(h); }

    static std::string home() {
        std::string h = SDL_GetUserFolder(SDL_FOLDER_HOME);
        while (h.size() > 1 && (h.back() == '/' || h.back() == '\\')) h.pop_back();
        return h;
    }
    static void open_folder(const std::string& folder) {
        std::string url = folder[0] == '/' ? "file://" : "file:///";   // Windows: file:///C:/…
        for (const char c : folder) {
            const auto u = static_cast<unsigned char>(c);
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", unsigned(u));
            url += (u < 128 && std::isalnum(u)) || std::strchr("/:-_.~", c) ? std::string(1, c) : std::string(hex);
        }
        SDL_OpenURL(url.c_str());
    }
    std::string save_report() const {   // next to the log; return: folder
        const fs::path file = setup::to_path(log_).parent_path() / "crash-report.txt";
        std::ofstream(file, std::ios::binary) << report_->text;
        return setup::to_utf8(file.parent_path());
    }

    bool has_texts(int lang) const { return std::count(state_.languages.begin(), state_.languages.end(), std::string(engine::language_sdb_suffix(lang))) != 0; }
    int start_language() const {   // chosen language, otherwise that of the game data, otherwise that of the system
        if (const int l = std::atoi(setup::read_setting(options_, "remaster_language").c_str()); l > 0 && l <= engine::kLanguageCount) return l - 1;
        for (int l = 0; l < engine::kLanguageCount; ++l) if (setup::read_setting(options_, "language") == std::to_string(l)) return l;
        for (int l = 0; l < engine::kLanguageCount; ++l) if (has_texts(l)) return l;
        int found = 0, n = 0;
        if (SDL_Locale** list = SDL_GetPreferredLocales(&n)) {
            constexpr const char* codes[] = {"en", "fr", "de", "it", "es"};
            for (int l = 0; n > 0 && l < engine::kLanguageCount; ++l) if (!std::strcmp(list[0]->language, codes[l])) found = l;
            SDL_free(list);
        }
        return found;
    }

    bool bind() {
        Rml::DataModelConstructor m = context_->CreateDataModel("launcher");
        if (!m) return false;
        if (auto d = m.RegisterStruct<Disc>()) { d.RegisterMember("what", &Disc::what); d.RegisterMember("ready", &Disc::ready); d.RegisterMember("optional", &Disc::optional); }
        m.RegisterArray<std::vector<Disc>>();
        m.Bind("discs", &discs_); m.Bind("importing", &importing_); m.Bind("percent", &percent_); m.Bind("note", &note_); m.Bind("bad", &bad_);
        m.Bind("ready", &state_.core); m.Bind("texts_missing", &texts_missing_); m.Bind("info", &info_); m.Bind("models", &models_); m.Bind("has_remaster", &has_remaster_);
        auto option = [&]<class T>(const char* name, T& v, auto changed) {
            m.BindFunc(name, [&v](Rml::Variant& out) { out = v; }, [this, &v, name, changed](const Rml::Variant& in) {
                const T to = in.Get<T>();
                if (to == v) return;
                v = to;
                model_.DirtyVariable(name);
                changed();
            });
        };
        option("fullscreen", choice_.fullscreen, [this] { save_choice(saves_, choice_); });
        option("skip_intro", choice_.skip_intro, [this] { save_choice(saves_, choice_); });
        option("debug", choice_.debug, [this] { save_choice(saves_, choice_); });
        option("window_size", size_, [this] { if (std::sscanf(size_.c_str(), "%dx%d", &choice_.width, &choice_.height) == 2) save_choice(saves_, choice_); });
        option("foreign", foreign_, [this] { setup::write_setting(options_, "remaster_bcmodels", foreign_ ? "1 -1" : "0 -1"); });
        option("volume", volume_, [this] { save_volume(saves_, volume_); });
        option("language", language_, [this] {
            setup::write_setting(options_, "remaster_language", std::to_string(language_ + 1) + " -1");
            if (has_texts(language_)) setup::write_setting(options_, "language", std::to_string(language_));
            refresh();
        });
        auto on = [&](const char* name, auto f) { m.BindEventCallback(name, [f](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) { f(args); }); };
        on("start", [this](const Rml::VariantList& a) {   // start(true): remaster, start(false): original
            if (!state_.core || importing_ || a.empty()) return;
            choice_.remaster = a[0].Get<bool>();
            result = Result::Start;
        });
        on("quit", [this](const Rml::VariantList&) { result = Result::Quit; });
        on("cancel", [this](const Rml::VariantList&) { if (progress_) progress_->cancel = true; });
        on("open", [](const Rml::VariantList& a) { if (!a.empty()) SDL_OpenURL(a[0].Get<Rml::String>().c_str()); });
        can_import_ = bool(import_model_);
        m.Bind("can_import", &can_import_); m.Bind("model_busy", &model_busy_); m.Bind("model_note", &model_note_); m.Bind("model_bad", &model_bad_);
        on("show_models", [this](const Rml::VariantList&) {
            if (!model_busy_ && model_count_) say_models("Imported models: " + std::to_string(model_count_()), false);
            set(models_, true, "models");
        });
        on("open_models", [this](const Rml::VariantList&) {
            std::error_code ec;
            const fs::path dir = fs::absolute(setup::to_path(saves_ + "/models"), ec).lexically_normal();
            fs::create_directories(dir, ec);
            open_folder(setup::to_utf8(dir));
        });
        on("pick_model_zip", [this](const Rml::VariantList&) {
            static constexpr SDL_DialogFileFilter filters[] = {{"ZIP", "zip;ZIP"}, {"*", "*"}};
            if (!model_busy_) SDL_ShowOpenFileDialog(picked, new std::shared_ptr<Picked>(picked_models_), win_, filters, 2, nullptr, true);
        });
        on("pick_model_folder", [this](const Rml::VariantList&) { if (!model_busy_) SDL_ShowOpenFolderDialog(picked, new std::shared_ptr<Picked>(picked_models_), win_, nullptr, false); });
        m.Bind("crash", &crash_); m.Bind("sent", &sent_); m.Bind("report", &report_text_);
        on("report_send", [this](const Rml::VariantList&) {   // opens the mail program, the player has to send it
            save_report();
            SDL_OpenURL(engine::mail_link(kMail, *report_).c_str());
            engine::dismiss_crash(log_, report_->id);
            set(sent_, true, "sent");
        });
        on("report_folder", [this](const Rml::VariantList&) { open_folder(save_report()); });
        m.Bind("gog_data", &gog_data_); m.Bind("gog_films", &gog_films_); m.Bind("gog_folder", &gog_folder_);
        option("gog", gog_, [this] { note_.clear(); refresh(); });
        m.Bind("remove", &remove_); m.Bind("has_data", &has_data_); m.Bind("base", &folder_);
        on("data_folder", [this](const Rml::VariantList&) {
            std::error_code ec;
            fs::create_directories(setup::to_path(base_), ec);
            open_folder(folder_);
        });
        on("data_remove", [this](const Rml::VariantList&) {
            set(remove_, false, "remove");
            if (importing_) return;
            const std::string failed = setup::remove_data(base_);
            state_ = setup::data_state(base_);
            if (failed.empty()) say("Game data deleted", false);
            else say("Cannot delete: " + failed, true);
            refresh();
        });
        on("report_close", [this](const Rml::VariantList&) { engine::dismiss_crash(log_, report_->id); set(crash_, false, "crash"); });
        on("pick_images", [this](const Rml::VariantList&) {
            static constexpr SDL_DialogFileFilter filters[] = {{"ISO, BIN, IMG", "iso;ISO;bin;BIN;img;IMG"}, {"*", "*"}};
            SDL_ShowOpenFileDialog(picked, new std::shared_ptr<Picked>(picked_), win_, filters, 2, nullptr, true);
        });
        on("pick_folder", [this](const Rml::VariantList&) { SDL_ShowOpenFolderDialog(picked, new std::shared_ptr<Picked>(picked_), win_, nullptr, false); });
        model_ = m.GetModelHandle();
        return true;
    }

    void load() {
        refresh();
        std::string rml = text_of(kRml);
        replace(rml, "@RCSS@", text_of(kRcss));
        replace(rml, "@VERSION@", engine::release_version());
        replace(rml, "@PROJECT@", kProject);
        replace(rml, "@MAIL@", kMail);
        replace(rml, "@SIZES@", sizes());
        replace(rml, "@PARTS@", parts());
        replace(rml, "@MODELS@", models());
        document_ = context_->LoadDocumentFromMemory(rml, "launcher");
        if (document_) document_->Show();
    }
    std::string sizes() const {   // what fits on the screen, plus the chosen one
        std::vector<std::pair<int, int>> list{{640, 480}, {960, 720}, {1280, 720}, {1280, 960}, {1600, 900}, {1920, 1080}, {1920, 1440}, {2560, 1440}, {3840, 2160}};
        SDL_Rect area{0, 0, 1920, 1080};
        SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(win_), &area);
        std::erase_if(list, [&](const auto& s) { return s.first > area.w || s.second > area.h; });
        const std::pair<int, int> own{choice_.width, choice_.height};
        if (!std::count(list.begin(), list.end(), own)) { list.push_back(own); std::sort(list.begin(), list.end()); }
        std::string out;
        for (const auto& [w, h] : list) out += "<option value=\"" + size_name(w, h) + "\">" + std::to_string(w) + " × " + std::to_string(h) + "</option>";
        return out;
    }
    static std::vector<std::array<std::string, 4>> table(const std::string& all) {   // tab-separated lines, first four fields; # = comment
        std::vector<std::array<std::string, 4>> out;
        std::string line;
        for (size_t p = 0; p < all.size();) {
            const size_t end = std::min(all.find('\n', p), all.size());
            line = all.substr(p, end - p);
            p = end + 1;
            if (line.empty() || line[0] == '#') continue;
            std::array<std::string, 4> f;
            size_t at = 0;
            for (std::string& s : f) { const size_t tab = std::min(line.find('\t', at), line.size()); s = Rml::StringUtilities::EncodeRml(line.substr(at, tab - at)); at = std::min(tab + 1, line.size()); }
            out.push_back(std::move(f));
        }
        return out;
    }
    std::string models() const {   // ship_models.tsv
        std::string out;
        for (const auto& f : table(text_of(kModels)))
            out += "<div class=\"mod\"><span class=\"m1\">" + f[0] + "</span><span class=\"m2\">" + f[1] + "</span><span class=\"m3\">" + f[2] + "</span><a class=\"m4\" data-event-click=\"open('" + f[3] + "')\">gamefront.com</a></div>";
        return out;
    }
    std::string parts() const {   // packaging/third_party.tsv
        std::string out;
        for (auto& f : table(text_of(kParts))) {
            if (f[2] == "-") f[2] = "not included";
            if (f[2] == "?") f[2] = "no formal license";
            std::string host = f[3].substr(std::min(f[3].size(), f[3].find("//") == std::string::npos ? 0 : f[3].find("//") + 2));
            if (host.rfind("www.", 0) == 0) host.erase(0, 4);
            if (host.rfind("github.com", 0) != 0) host = host.substr(0, host.find('/'));
            out += "<div class=\"part\"><span class=\"p1\">" + f[0] + "</span><span class=\"p2\">" + f[1] + "</span><span class=\"p3\">" + f[2] + "</span>";
            if (!host.empty()) out += "<a class=\"p4\" data-event-click=\"open('" + f[3] + "')\">" + host + "</a>";
            out += "</div>";
        }
        return out;
    }

    void refresh() {
        discs_.clear();
        for (int d = 0; d < setup::kDiscs; ++d) discs_.push_back({d == setup::kExpansion ? "Chekov's Lost Missions" : d ? "Films" : "Game data, music, films", state_.disc[size_t(d)], d == setup::kExpansion});
        texts_missing_ = state_.core && !has_texts(language_);
        has_data_ = setup::has_data(base_);
        gog_folder_ = setup::linked_media(base_);
        gog_data_ = state_.core && !gog_folder_.empty();
        gog_films_ = !gog_folder_.empty() && std::all_of(state_.disc.begin(), state_.disc.begin() + setup::kExpansion, [](bool d) { return d; });
        if (note_.empty()) say(gog_ ? "You can also drag the folder into the window" : "You can also drag the images into the window", false);
        for (const char* v : {"gog_folder", "gog_data", "gog_films", "discs", "ready", "texts_missing", "has_data"}) model_.DirtyVariable(v);
    }

    void import(std::vector<std::string> paths) {
        if (importing_) return;
        progress_ = std::make_unique<setup::ImportProgress>();
        finished_ = false;
        importing_ = true;
        percent_ = 0;
        for (const char* v : {"importing", "percent"}) model_.DirtyVariable(v);
        say("", false);
        if (worker_.joinable()) worker_.join();
        worker_ = std::thread([this, list = std::move(paths)] { imported_ = setup::import_data(list, base_, *progress_); finished_ = true; });
    }
    void finish() {
        worker_.join();
        importing_ = false;
        model_.DirtyVariable("importing");
        state_ = setup::data_state(base_);
        using E = setup::ImportError;
        const std::string& file = imported_.file;
        switch (imported_.error) {
            case E::None: say(imported_.linked ? "Game data ready" : "Game data copied", false); break;
            case E::Cancelled: say("Cancelled. Choose the images again to continue.", true); break;
            case E::NoSpace: say("Not enough disk space. Missing MB: " + imported_.detail, true); break;
            case E::WriteFailed: say("Cannot write: " + imported_.detail, true); break;
            case E::NotTheGame: say("No game data found in: " + file, true); break;
            case E::Unreadable: say(file.rfind("setup_starfleet_academy", 0) == 0 ? "This is the GOG installer. Install or unpack it first, then choose the folder on the tab GOG." : "Not readable: " + file, true); break;
        }
        if (imported_.error == E::None) set(gog_, imported_.linked, "gog");
        set(language_, start_language(), "language");
        refresh();
    }

    SDL_Window* win_;
    std::string base_, saves_, log_, options_;
    std::optional<engine::CrashReport> report_;
    Rml::String report_text_;
    bool crash_ = false, sent_ = false;
    Choice& choice_;
    bool has_remaster_;
    Rml::Context* context_ = nullptr;
    Rml::ElementDocument* document_ = nullptr;
    Rml::DataModelHandle model_;
    std::shared_ptr<Picked> picked_ = std::make_shared<Picked>();
    std::vector<std::string> dropped_;
    std::function<ModelImport(const std::string&)> import_model_;
    std::function<int()> model_count_;
    std::shared_ptr<Picked> picked_models_ = std::make_shared<Picked>();
    std::thread model_worker_;
    std::atomic<bool> models_finished_{false};
    ModelImport imported_models_;
    Rml::String model_note_;
    bool can_import_ = false, model_busy_ = false, model_bad_ = false;
    setup::DataState state_;
    std::vector<Disc> discs_;
    std::unique_ptr<setup::ImportProgress> progress_;
    std::atomic<bool> finished_{false};
    setup::ImportResult imported_;
    std::thread worker_;
    Rml::String note_, size_, folder_, gog_folder_;
    bool importing_ = false, bad_ = false, info_ = false, models_ = false, remove_ = false, has_data_ = false, foreign_ = true, texts_missing_ = false, gog_ = false, gog_data_ = false, gog_films_ = false;
    int percent_ = 0, volume_ = 100, language_ = 0;
};

SDL_Window* make_window() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_Rect area{0, 0, kWidth, kHeight};
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    SDL_GetDisplayUsableBounds(display, &area);
    // Windows and X11 count pixels: enlarge the window by the scaling of the screen, at most up to the edge
    const float fit = std::min(std::max(1.f, SDL_GetDisplayContentScale(display)), std::min(float(area.w) / kWidth, float(area.h) * .94f / kHeight));
    SDL_Window* w = SDL_CreateWindow("SFA Remastered", int(kWidth * fit), int(kHeight * fit), SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (w) {
        SDL_SetWindowMinimumSize(w, kWidth / 2, kHeight / 2);
        SDL_SetWindowAspectRatio(w, float(kWidth) / kHeight, float(kWidth) / kHeight);   // the stars leave out the texts
    }
    return w;
}

Result loop(SDL_Window* win, const Setup& setup, Choice& choice) {
    Renderer renderer;
    if (!renderer) return Result::Unavailable;
    SystemInterface_SDL system(win);
    Rml::SetSystemInterface(&system);
    Rml::SetRenderInterface(&renderer);
    if (!Rml::Initialise()) return Result::Unavailable;
    Result result = Result::Unavailable;
    Rml::LoadFontFace({kRegular, sizeof kRegular}, "Inter", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal);
    Rml::LoadFontFace({kSemibold, sizeof kSemibold}, "Inter", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight(600));
    {
        Rml::Context* context = Rml::CreateContext("launcher", {kWidth, kHeight});
        Launcher app(win, setup, choice);
        if (context && app.open(context)) {
            while (app.step()) {
                int w = 0, h = 0;
                SDL_GetWindowSizeInPixels(win, &w, &h);
                context->SetDimensions({w, h});
                context->SetDensityIndependentPixelRatio(std::min(float(w) / kWidth, float(h) / kHeight));
                context->Update();
                renderer.SetViewport(w, h);
                renderer.BeginFrame();
                renderer.Clear();
                context->Render();
                renderer.EndFrame();
                SDL_GL_SwapWindow(win);
                SDL_Event e;
                const double wait = app.busy() ? .05 : std::clamp(context->GetNextUpdateDelay(), .01, .2);   // hardly any load when idle
                for (bool more = SDL_WaitEventTimeout(&e, int(wait * 1000)); more; more = SDL_PollEvent(&e)) {
                    if (e.type == SDL_EVENT_QUIT) app.result = Result::Quit;
                    else if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) app.drop(e.drop.data);
                    else if (e.type == SDL_EVENT_DROP_COMPLETE) app.drop_done();
                    else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) app.escape();
                    else RmlSDL::InputEventHandler(context, win, e);
                }
            }
            result = app.result;
        }
        Rml::RemoveContext("launcher");
    }
    Rml::Shutdown();
    return result;
}
} // namespace

Choice load_choice(const std::string& saves) {
    const std::string file = saves + "/launcher.cfg";
    Choice c;
    if (const std::string v = setup::read_setting(file, "display"); !v.empty()) c.fullscreen = v != "window";
    c.skip_intro = setup::read_setting(file, "skipintro") == "1";
    c.debug = setup::read_setting(file, "debug") == "1";
    int w = 0, h = 0;
    if (std::sscanf(setup::read_setting(file, "size").c_str(), "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240 && w <= 16384 && h <= 16384) { c.width = w; c.height = h; }
    return c;
}

void save_choice(const std::string& saves, const Choice& c) {
    const std::string file = saves + "/launcher.cfg";
    setup::write_setting(file, "display", c.fullscreen ? "fullscreen" : "window");
    setup::write_setting(file, "skipintro", c.skip_intro ? "1" : "0");
    setup::write_setting(file, "debug", c.debug ? "1" : "0");
    setup::write_setting(file, "size", std::to_string(c.width) + "x" + std::to_string(c.height));
}

namespace {
constexpr int kFull = 0x7fff;
int volume_of(const std::string& saves, const char* key) {
    const std::string v = setup::read_setting(saves + "/options.cfg", key);
    return v.empty() ? kFull : std::clamp(std::atoi(v.c_str()), 0, kFull);
}
} // namespace

int load_volume(const std::string& saves) {
    return int(std::lround(std::max(volume_of(saves, "musicvolume"), volume_of(saves, "efxvolume")) * 100. / kFull));
}

void save_volume(const std::string& saves, int percent) {
    const int music = volume_of(saves, "musicvolume"), effects = volume_of(saves, "efxvolume"), most = std::max(music, effects);
    const double to = std::clamp(percent, 0, 100) / 100. * kFull;
    for (const auto& [key, v] : {std::pair<const char*, int>{"musicvolume", music}, {"efxvolume", effects}})
        setup::write_setting(saves + "/options.cfg", key, std::to_string(int(std::lround(most ? to * v / most : to))));
}

void set_window_icon(SDL_Window* window) {
    formats::Rgba icon = png_of(kWindowIcon);
    if (SDL_Surface* s = SDL_CreateSurfaceFrom(icon.width, icon.height, SDL_PIXELFORMAT_RGBA32, icon.data.data(), icon.width * 4)) {
        SDL_SetWindowIcon(window, s);
        SDL_DestroySurface(s);
    }
}

Result run(const Setup& setup, Choice& choice) {
    choice = load_choice(setup.saves);
    if (!SDL_Init(SDL_INIT_VIDEO)) return Result::Unavailable;
    Result result = Result::Unavailable;
    if (SDL_Window* win = make_window()) {
#ifndef __APPLE__   // there SDL would replace the Dock icon of the application bundle
        set_window_icon(win);
#endif
        if (SDL_GLContext gl = SDL_GL_CreateContext(win)) {
            SDL_GL_SetSwapInterval(1);
            if (RmlGL3::Initialize()) { result = loop(win, setup, choice); RmlGL3::Shutdown(); }
            SDL_GL_DestroyContext(gl);
        }
        SDL_DestroyWindow(win);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return result;
}

} // namespace sfa::launcher
