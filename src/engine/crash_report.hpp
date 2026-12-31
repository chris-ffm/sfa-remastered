#pragma once
// Crash report: looks for the last crash in the log (crash.cpp writes it there) and turns it into a mail that the player sends.
#include <optional>
#include <string>

namespace sfa::engine {

struct CrashReport {
    std::string id;        // recognises the same crash again
    std::string subject, body;   // short version for the mail
    std::string text;      // full report for the file
};

// Last crash, as long as it is not noted as dealt with. home: user directory, obscured together with user name and IP addresses.
std::optional<CrashReport> pending_crash(const std::string& log_path, const std::string& home);
void dismiss_crash(const std::string& log_path, const std::string& id);   // remembers it in <log_path>.seen
std::string without_personal_data(std::string text, const std::string& home);
// mailto address, at most max_length characters (Windows cuts off long ones): the text is shortened at the end for this
std::string mail_link(const std::string& address, const CrashReport& report, size_t max_length = 1900);

} // namespace sfa::engine
