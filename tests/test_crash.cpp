#include "engine/crash.hpp"
#include "test.hpp"

#include <csignal>
#include <exception>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include <sys/wait.h>
#include <unistd.h>

using namespace sfa::engine;
namespace fs = std::filesystem;

namespace {
std::string read_all(const fs::path& p) { std::ifstream f(p); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }
fs::path temp_dir(const char* name) {
    fs::path d = fs::temp_directory_path() / (std::string("sfa-test-") + name + "-" + std::to_string(::getpid()));
    fs::remove_all(d);
    return d;
}
// child process sets up the handler and runs crash; returns: signal the child ended with (0 = normal)
template <class F> int run_child(const std::string& log, F crash) {
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::close(2);   // stderr of the child silent (the call chain is in the file)
        install_crash_handler(log);
        crash();
        ::_exit(0);
    }
    int st = 0;
    ::waitpid(pid, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : 0;
}
} // namespace

TEST("Log location: macOS ~/Library/Logs, otherwise XDG_STATE_HOME or ~/.local/state, without HOME the working folder") {
    CHECK(default_log_path("/Users/c", nullptr, true) == "/Users/c/Library/Logs/StarfleetAcademyPort/sfa.log");
    CHECK(default_log_path("/Users/c", "/x/state", true) == "/Users/c/Library/Logs/StarfleetAcademyPort/sfa.log");
    CHECK(default_log_path("/home/c", nullptr, false) == "/home/c/.local/state/starfleet-academy-port/sfa.log");
    CHECK(default_log_path("/home/c", "", false) == "/home/c/.local/state/starfleet-academy-port/sfa.log");
    CHECK(default_log_path("/home/c", "/x/state", false) == "/x/state/starfleet-academy-port/sfa.log");
    CHECK(default_log_path(nullptr, nullptr, false) == "sfa.log");
}

TEST("Log file: folder is created, a too large file becomes .1") {
    const fs::path d = temp_dir("rot");
    const std::string log = (d / "a" / "sfa.log").string();
    CHECK(prepare_log_file(log, 10));
    CHECK(fs::is_directory(d / "a"));
    { std::ofstream(log) << "12345"; }
    CHECK(prepare_log_file(log, 10) && fs::exists(log) && !fs::exists(log + ".1"));   // small enough: stays
    { std::ofstream(log) << "0123456789ABC"; }
    CHECK(prepare_log_file(log, 10) && !fs::exists(log) && read_all(log + ".1") == "0123456789ABC");
    fs::remove_all(d);
}

TEST("Crash handler: SIGSEGV writes signal and call chain into the log and ends with the same signal") {
    const fs::path d = temp_dir("segv");
    fs::create_directories(d);
    const std::string log = (d / "sfa.log").string();
    { std::ofstream(log) << "last line before\n"; }
    const int sig = run_child(log, [] { std::raise(SIGSEGV); });
    CHECK(sig == SIGSEGV);
    const std::string s = read_all(log);
    CHECK(s.find("last line before\n") == 0);                     // appended, nothing overwritten
    CHECK(s.find("!!!! crash: SIGSEGV") != std::string::npos);
    CHECK(s.find("load address 0x") != std::string::npos);
    CHECK(s.find("call chain:\n") != std::string::npos);
    CHECK(s.find("---- end (crash) ----") != std::string::npos);
    fs::remove_all(d);
}

TEST("Crash handler: unhandled exception with type and text, ends through SIGABRT") {
    const fs::path d = temp_dir("exc");
    fs::create_directories(d);
    const std::string log = (d / "sfa.log").string();
    // like an exception that nobody catches (the test frame otherwise catches itself): terminate with an active exception
    const int sig = run_child(log, [] { try { throw std::runtime_error("file broken"); } catch (...) { std::terminate(); } });
    CHECK(sig == SIGABRT);
    const std::string s = read_all(log);
    CHECK(s.find("!!!! crash: unhandled: exception of type std::runtime_error: file broken") != std::string::npos);
    CHECK(s.find("SIGABRT") == std::string::npos);                    // abort afterwards does not report a second time
    CHECK(s.find("call chain:\n") != std::string::npos);
    fs::remove_all(d);
}

TEST("Program state for the header names system and architecture") {
    const std::string b = build_info();
    CHECK(!b.empty() && b.find(", ") != std::string::npos);
}
