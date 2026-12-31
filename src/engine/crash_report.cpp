#include "engine/crash_report.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <regex>
#include <vector>

namespace sfa::engine {

namespace {
std::vector<std::string> lines_of(const std::string& path) {
    std::vector<std::string> out;
    std::ifstream in(path, std::ios::binary);
    for (std::string l; std::getline(in, l);) { if (!l.empty() && l.back() == '\r') l.pop_back(); out.push_back(std::move(l)); }
    return out;
}
bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }

std::string hash(const std::string& s) {   // FNV-1a
    uint64_t h = 14695981039346656037ull;
    for (const char c : s) h = (h ^ uint8_t(c)) * 1099511628211ull;
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
}

uint64_t last_hex(const std::string& s) {   // last address of the line (Linux "[0x…]", macOS "0x… name + n")
    const size_t p = s.rfind("0x");
    return p == std::string::npos ? 0 : std::strtoull(s.c_str() + p, nullptr, 16);
}

void replace_all(std::string& s, const std::string& what, const std::string& by) {
    for (size_t p = 0; !what.empty() && (p = s.find(what, p)) != std::string::npos; p += by.size()) s.replace(p, what.size(), by);
}

std::string encode(const std::string& s) {
    std::string out;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else if (c == '\n') out += "%0D%0A";
        else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", u); out += b; }
    }
    return out;
}
} // namespace

std::string without_personal_data(std::string t, const std::string& home) {
    if (home.size() > 1) {
        replace_all(t, home, "~");
        const std::string user = home.substr(home.find_last_of("/\\") + 1);
        for (const char* sep : {"/", "\\"}) if (user.size() > 1) replace_all(t, sep + user + sep, std::string(sep) + "user" + sep);   // z. B. /media/NAME/
    }
    static const std::regex ip(R"(\b\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b)");
    return std::regex_replace(t, ip, "x.x.x.x");
}

std::optional<CrashReport> pending_crash(const std::string& log_path, const std::string& home) {
    std::vector<std::string> log = lines_of(log_path);
    auto find = [&] { return std::find_if(log.rbegin(), log.rend(), [](const std::string& l) { return starts(l, "!!!! "); }); };
    auto hit = find();
    if (hit == log.rend()) { log = lines_of(log_path + ".1"); hit = find(); }   // large log set aside at start
    if (hit == log.rend()) return std::nullopt;
    const size_t at = size_t(log.rend() - hit) - 1;
    size_t begin = at, end = at + 1;
    while (begin > 0 && !starts(log[begin], "---- Start ")) --begin;
    while (end < log.size() && !starts(log[end], "---- Start ") && !starts(log[end], "---- end (crash)")) ++end;

    CrashReport r;
    r.id = hash(log[begin] + "\n" + log[at] + "\n" + (at + 1 < end ? log[at + 1] : ""));   // the load address distinguishes equal crashes
    const std::vector<std::string> seen = lines_of(log_path + ".seen");
    if (!seen.empty() && seen[0] == r.id) return std::nullopt;

    auto last = [&](const char* part) -> std::string {   // last line before the crash that contains part
        for (size_t i = at; i-- > begin;) if (log[i].find(part) != std::string::npos) return log[i];
        return {};
    };
    std::string trace;
    uint64_t base = 0;
    for (size_t i = at + 1; i < end; ++i) {
        if (starts(log[i], "load address ")) { base = std::strtoull(log[i].c_str() + 13, nullptr, 16); continue; }
        const uint64_t a = last_hex(log[i]);
        if (!base || a < base || a - base > (1u << 30)) continue;   // foreign library
        char b[24];
        std::snprintf(b, sizeof b, " %llx", static_cast<unsigned long long>(a - base));
        trace += b;
    }
    const size_t from = at - std::min<size_t>(at - begin, 200);
    std::string head = log[begin] + "\n";
    for (const char* part : {"graphics: ", "Setting current mission", "film: "}) if (const std::string l = last(part); !l.empty()) head += l + "\n";
    head += log[at] + "\n";

    r.subject = "SFA Remastered crash report " + r.id.substr(0, 8);
    r.body = head + (trace.empty() ? "" : "Trace:" + trace + "\n") + "\nLast log lines (newest first):\n";
    for (size_t i = at, n = 0; i-- > begin + 1 && n < 25;) if (!log[i].empty()) { r.body += log[i] + "\n"; ++n; }   // cutting happens at the end, so the newest comes first
    r.text = r.subject + "\n\n" + head + "\n";
    for (size_t i = from; i < end; ++i) r.text += log[i] + "\n";
    r.body = without_personal_data(r.body, home);
    r.text = without_personal_data(r.text, home);
    return r;
}

void dismiss_crash(const std::string& log_path, const std::string& id) { std::ofstream(log_path + ".seen") << id << "\n"; }

std::string mail_link(const std::string& address, const CrashReport& report, size_t max_length) {
    const std::string head = "mailto:" + address + "?subject=" + encode(report.subject) + "&body=";
    std::string body;
    for (size_t p = 0; p < report.body.size();) {   // whole lines only
        const size_t end = std::min(report.body.find('\n', p), report.body.size() - 1) + 1;
        const std::string line = encode(report.body.substr(p, end - p));
        if (head.size() + body.size() + line.size() > max_length) break;
        body += line;
        p = end;
    }
    return head + body;
}

} // namespace sfa::engine
