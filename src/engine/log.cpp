// Log of the engine: console, file sfa.log
#include "engine/engine.hpp"
#include "engine/engine_internal.hpp"
#include "engine/crash.hpp"

#include <ctime>

namespace sfa::engine {

// ------------------------------------------------------------------ log
void Engine::set_log_file(const std::string& path, const std::string& note) {
    if (log_file_.is_open()) log_file_.close();
    log_file_.open(path, std::ios::app);
    if (!log_file_) return;
    char when[32] = "?";
    const std::time_t t = std::time(nullptr);
    if (const std::tm* tm = std::localtime(&t)) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", tm);
    log_file_ << "---- Start " << when << " | " << build_info() << (note.empty() ? "" : " | ") << note << " ----\n" << std::flush;
}

void Engine::log_line(const std::string& text) {
    log_.push_back(text);
    if (log_file_.is_open()) log_file_ << '[' << now_ << "] " << text << '\n' << std::flush;
}

} // namespace sfa::engine
