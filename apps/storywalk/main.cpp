// sfa-storywalk: walks through an academy day (gNNx.int) without a window and tries every option of every choice window (depth first
// search, a new run per path). Films and messages are skipped with the space bar, choices are made by left click as in the original.
// Output: per path a file <out>/<script>_<path>.log with the log and a line "PATH <choices> END <reason>" on stdout.
// Usage: sfa-storywalk <data root> <script> <output folder> [maximum paths = 400] [name=value ...]
// name=value sets external variables before the first tick (saved state of earlier days, e.g. Next_Study_Scene=70 from G22).
#include "engine/engine.hpp"

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <string>
#include <vector>

using sfa::engine::Engine;

namespace {
struct Result { std::string end; std::vector<int> branches; };   // branches: number of options per choice window in path order

int option_count(const Engine& e) {
    int n = 0, x = 0, y = 0;
    while (e.dialog_option_point(n, x, y)) ++n;
    return n;
}

Result walk(const std::string& root, const std::string& script, const std::vector<int>& choices, const std::string& logfile, const std::vector<std::string>& ext) {
    Result r;
    Engine e(root);
    e.debug_set_subtitles(true);
    e.start(script);
    for (const auto& v : ext) { const size_t eq = v.find('='); if (eq != std::string::npos) e.debug_cmd("setvar " + v.substr(0, eq) + " " + v.substr(eq + 1)); }
    size_t next = 0, seen = 0;
    uint32_t idle_since = 0;
    for (uint32_t t = 0; t <= 900000; t += 20) {
        e.update(t);                                     // load first (the film is logged), then skip
        if (e.dialog_active() && !e.dialog_film_loading()) {
            e.key(44);                                   // skip film/message (0x407600)
            if (const int n = option_count(e); n > 0) {
                const int pick = next < choices.size() ? choices[next] : 0;
                ++next;
                r.branches.push_back(n);
                int x = 0, y = 0;
                e.dialog_option_point(pick, x, y);
                e.mouse_move(x, y); e.mouse_button(x, y, true); e.mouse_button(x, y, false);
            }
        }
        bool ended = false;
        for (; seen < e.log().size(); ++seen) {
            const std::string& l = e.log()[seen];
            idle_since = t;
            if (l.find("mainmenu(set") != std::string::npos) { r.end = "menu: " + l; ended = true; }
        }
        if (ended) break;
        if (!e.dialog_active() && t - idle_since > 30000) { r.end = "quiet for 30 s"; break; }
        if (t == 900000) r.end = "time limit 900 s";
    }
    e.debug_cmd("exts");                                 // state of the external variables at the end (saved state for later days)
    std::ofstream out(logfile);
    for (const auto& l : e.log()) out << l << '\n';
    return r;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: sfa-storywalk <data root> <script> <output folder> [maximum paths]\n"); return 2; }
    const std::string root = argv[1], script = argv[2], outdir = argv[3];
    const size_t limit = argc > 4 ? size_t(std::atoi(argv[4])) : 400;
    std::vector<std::string> ext;
    for (int i = 5; i < argc; ++i) ext.push_back(argv[i]);
    std::string tag;   // file name: append the variable values so that runs with different states do not overwrite each other
    for (const auto& v : ext) tag += "_" + v.substr(v.find('=') + 1);
    std::deque<std::vector<int>> todo{{}};
    size_t runs = 0;
    while (!todo.empty() && runs < limit) {
        const std::vector<int> c = todo.front();
        todo.pop_front();
        std::string id;
        for (int v : c) id += std::to_string(v);
        Result r;
        try { r = walk(root, script, c, outdir + "/" + script + tag + "_" + (id.empty() ? "-" : id) + ".log", ext); }
        catch (const std::exception& ex) { r.end = std::string("exception: ") + ex.what(); }
        ++runs;
        // new branches: at every window behind the given prefix all further options
        std::string full;
        std::vector<int> path = c;
        for (size_t k = 0; k < r.branches.size(); ++k) {
            if (k >= path.size()) {
                for (int o = 1; o < r.branches[k]; ++o) { std::vector<int> n = path; n.push_back(o); todo.push_back(n); }
                path.push_back(0);
            }
            full += std::to_string(path[k]) + "/" + std::to_string(r.branches[k]) + " ";
        }
        std::printf("PATH %s END %s | %s\n", id.empty() ? "-" : id.c_str(), r.end.c_str(), full.c_str());
        std::fflush(stdout);
    }
    if (!todo.empty()) std::printf("ABORTED: %zu paths open (limit %zu)\n", todo.size(), limit);
    return 0;
}
