#pragma once
// Crash log and location of the log (not in the original; diagnostic aid of the port).
// On signals (SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT) and unhandled exceptions the handler writes signal, address,
// load address of the program and the call chain to the end of the log and to stderr. Then the program ends as without a
// handler (same signal), so that macOS still creates its crash report (~/Library/Logs/DiagnosticReports/*.ips).
#include <cstdint>
#include <string>

namespace sfa::engine {

// Default for the log file: macOS ~/Library/Logs/StarfleetAcademyPort/sfa.log,
// otherwise $XDG_STATE_HOME/starfleet-academy-port/sfa.log or ~/.local/state/starfleet-academy-port/sfa.log.
// Without HOME: "sfa.log" in the working directory. apple chooses the rule (tests check both).
std::string default_log_path(const char* home, const char* xdg_state, bool apple);
std::string default_log_path();   // with the values of this system

// Create the directory of the file; if the file is larger than max_bytes it becomes <path>.1 (an older .1 is replaced).
// false if the directory cannot be created.
bool prepare_log_file(const std::string& path, uint64_t max_bytes);

// program version for the header line: version (git describe at build time), system, architecture
std::string build_info();

// Version as the player sees it: only the tag without "v", e.g. "0.9.0-beta.2" from "v0.9.0-beta.2-3-g1a2b3c4-dirty"
std::string release_version(std::string describe);
std::string release_version();   // of this program

// Install the handler; empty log_path = stderr only. Calling it again replaces the target file.
void install_crash_handler(const std::string& log_path);
// write a line into the crash targets at once (log file and stderr), e.g. for exceptions that main catches
void crash_note(const std::string& line);

} // namespace sfa::engine
