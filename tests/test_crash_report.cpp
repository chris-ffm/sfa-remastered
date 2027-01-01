// Crash report (src/engine/crash_report): find the crash, remove personal data, limit the mail
#include "engine/crash.hpp"
#include "engine/crash_report.hpp"
#include "test.hpp"

#include <filesystem>
#include <fstream>

using namespace sfa::engine;
namespace fs = std::filesystem;

namespace {
struct Log {
    std::string path = (fs::temp_directory_path() / "sfa_report_test" / "sfa.log").string();
    Log() { fs::remove_all(fs::path(path).parent_path()); fs::create_directories(fs::path(path).parent_path()); }
    ~Log() { fs::remove_all(fs::path(path).parent_path()); }
    void add(const std::string& s) const { std::ofstream(path, std::ios::app) << s; }
};
const char* const kCrash =
    "---- Start 2026-12-29 10:00:00 | v0.9.0, Linux x86_64 | command: sfa-game --root /home/anna/data ----\n"
    "[0] graphics: test card, OpenGL 4.6\n[5] Setting current mission to 1\n[9] Setting current mission to 7\n[10] connected to 192.168.1.20\n"
    "\n!!!! crash: SIGSEGV (memory access), address 0x0\nload address 0x55550000 (addr2line …)\ncall chain:\n"
    "/media/anna/game/sfa-game(_Zfoo+0x12) [0x55551234]\n/lib/libc.so.6(+0x3fdf0) [0x7f0000003fdf0]\n---- end (crash) ----\n";
} // namespace

TEST("Crash report: data from the log, without user name and IP address; done stays done") {
    const Log log;
    log.add("---- Start 2026-12-29 09:00:00 | v0.9.0 ----\n[1] all fine\n");
    CHECK(!pending_crash(log.path, "/home/anna"));
    log.add(kCrash);
    log.add("---- Start 2026-12-29 11:00:00 | v0.9.0 ----\n[1] played without the launcher afterwards\n");
    const auto r = pending_crash(log.path, "/home/anna");
    CHECK(r.has_value());
    for (const std::string* s : {&r->body, &r->text}) {
        CHECK(s->find("anna") == std::string::npos && s->find("192.168") == std::string::npos);
        CHECK(s->find("test card") != std::string::npos && s->find("SIGSEGV") != std::string::npos && s->find("trailing") == std::string::npos);
    }
    CHECK(r->body.find("Trace: 1234\n") != std::string::npos);                 // address from the load address, without foreign library
    CHECK(r->body.find("mission to 7\n!!!!") != std::string::npos);            // the running mission, not the first
    CHECK(r->text.find("libc") != std::string::npos);
    dismiss_crash(log.path, r->id);
    CHECK(!pending_crash(log.path, "/home/anna"));
    std::string again = kCrash;
    again.replace(again.find("0x55550000"), 10, "0x66660000");
    log.add(again);
    CHECK(pending_crash(log.path, "/home/anna").has_value());                  // new crash at the same place
    fs::rename(log.path, log.path + ".1");
    CHECK(pending_crash(log.path, "/home/anna").has_value());                  // log put aside at start
}

TEST("Crash report: mail stays below the length limit and breaks only at lines") {
    CrashReport r;
    r.subject = "a b&c";
    for (int i = 0; i < 200; ++i) r.body += "line ä " + std::to_string(i) + "\n";
    const std::string m = mail_link("x@y.z", r);
    CHECK(m.size() <= 1900 && m.size() > 1800);
    CHECK(m.rfind("mailto:x@y.z?subject=a%20b%26c&body=line%20%C3%A4%200%0D%0A", 0) == 0);
    CHECK(m.substr(m.size() - 6) == "%0D%0A");
}

TEST("Version for the player: only the tag, without v and build details") {
    CHECK(release_version("v0.9.0-beta.2") == "0.9.0-beta.2");
    CHECK(release_version("v0.9.0-beta.2-3-g1a2b3c4") == "0.9.0-beta.2");
    CHECK(release_version("v1.0.0-12-gabcdef0-dirty") == "1.0.0");
    CHECK(release_version("v1.0.0-dirty") == "1.0.0");
    CHECK(release_version("unknown") == "unknown");
}
