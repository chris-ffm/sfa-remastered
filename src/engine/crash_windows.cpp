// Crash handler for Windows (counterpart of the signal part in crash.cpp), same lines in the log
#ifdef _WIN32
#include "engine/crash.hpp"

#include <windows.h>

#include <dbghelp.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>

namespace sfa::engine {

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
bool g_done = false;   // report only the first crash

void out(const char* s) {
    DWORD n = 0;
    const DWORD len = DWORD(std::strlen(s));
    if (g_file != INVALID_HANDLE_VALUE) WriteFile(g_file, s, len, &n, nullptr);
    if (const HANDLE err = GetStdHandle(STD_ERROR_HANDLE); err && err != INVALID_HANDLE_VALUE) WriteFile(err, s, len, &n, nullptr);
}

void out_trace(CONTEXT context) {
    char b[160];
    const HANDLE process = GetCurrentProcess(), thread = GetCurrentThread();
    std::snprintf(b, sizeof b, "load address 0x%llx (addr2line -e sfa-game.exe <0x140000000 + address - load address>)\ncall chain:\n", reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr)));
    out(b);
    SymInitialize(process, nullptr, TRUE);
    STACKFRAME64 f{};
#if defined(_M_X64) || defined(__x86_64__)
    constexpr DWORD machine = IMAGE_FILE_MACHINE_AMD64;
    f.AddrPC.Offset = context.Rip; f.AddrFrame.Offset = context.Rbp; f.AddrStack.Offset = context.Rsp;
#else
#error "Windows x86_64 only"
#endif
    f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 64 && StackWalk64(machine, process, thread, &f, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++i) {
        std::snprintf(b, sizeof b, "%d 0x%llx\n", i, static_cast<unsigned long long>(f.AddrPC.Offset));
        out(b);
    }
    out("---- end (crash) ----\n");
    if (g_file != INVALID_HANDLE_VALUE) FlushFileBuffers(g_file);
}

LONG WINAPI on_exception(EXCEPTION_POINTERS* e) {
    if (!g_done) {
        g_done = true;
        char b[120];
        const char* name = e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? " (memory access)" : e->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW ? " (stack overflow)" : "";
        std::snprintf(b, sizeof b, "\n!!!! crash: exception 0x%08lx%s, address %p\n", e->ExceptionRecord->ExceptionCode, name, e->ExceptionRecord->ExceptionAddress);
        out(b);
        out_trace(*e->ContextRecord);
    }
    return EXCEPTION_CONTINUE_SEARCH;   // Windows ends the program as without a handler
}

void report_here(const std::string& what) {
    if (g_done) return;
    g_done = true;
    out(("\n!!!! crash: " + what + "\n").c_str());
    CONTEXT c{};
    RtlCaptureContext(&c);
    out_trace(c);
}

void on_abort(int) { report_here("SIGABRT (abort)"); }

void on_terminate() {
    std::string what = "std::terminate without exception";
    if (std::current_exception()) {
        what = "unhandled: unknown exception";
        try { throw; } catch (const std::exception& e) { what = std::string("unhandled: ") + e.what(); } catch (...) {}
    }
    report_here(what);
    std::abort();
}
} // namespace

void install_crash_handler(const std::string& log_path) {
    if (g_file != INVALID_HANDLE_VALUE) { CloseHandle(g_file); g_file = INVALID_HANDLE_VALUE; }
    if (!log_path.empty())
        g_file = CreateFileW(std::filesystem::path(log_path).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    ULONG reserve = 64 * 1024;   // so that a stack overflow is still reported as well
    SetThreadStackGuarantee(&reserve);
    SetUnhandledExceptionFilter(on_exception);
    std::signal(SIGABRT, on_abort);
    std::set_terminate(on_terminate);
}

void crash_note(const std::string& line) { out((line + "\n").c_str()); }

} // namespace sfa::engine
#endif
