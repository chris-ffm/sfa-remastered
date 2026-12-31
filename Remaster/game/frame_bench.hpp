#pragma once
// Performance measurement (console "bench [seconds]"): time per section of a frame on the processor and on the graphics card. Set a measuring point:
//     const FrameBench::Span span("Sky");         // until the end of the block, also nested and several times per frame
// Without a running measurement a point only costs one query. Graphics card: timestamps (GL_TIMESTAMP), fetched a few frames later so that
// the measurement does not slow things down itself.
#include "gl.hpp"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace sfa::remaster {

class FrameBench {
public:
    struct Stats { double mean = 0, p95 = 0, p99 = 0, max = 0; };
    static Stats stats(std::vector<double> values);   // milliseconds per frame

    // sync: glFinish at every section border, so the processor time contains the work of the graphics card. For systems without time stamps (macOS); slower as a whole
    void start(double seconds, uint64_t now_ns, bool gpu, bool sync = false);
    bool running() const { return running_; }
    void begin_frame(uint64_t now_ns);
    bool end_frame(uint64_t now_ns);                  // true = the measurement is finished, fetch report()
    void add(const char* name, double ms);            // time measured elsewhere, counts towards the next frame
    int enter(const char* name, uint64_t now_ns);
    void leave(int span, uint64_t now_ns);
    std::vector<std::string> report();                // lines for the log

    class Span {
    public:
        explicit Span(const char* name);
        ~Span();
        Span(const Span&) = delete;
        Span& operator=(const Span&) = delete;
    private:
        int id_ = -1;
    };

private:
    struct Point { std::string name; int parent = -1; double now = 0; std::vector<double> cpu, gpu; };
    struct Open { size_t point; uint64_t begin; GLuint q0, q1; };
    struct Frame { std::vector<Open> spans; };
    size_t point(const std::string& name, int parent);
    GLuint stamp();
    void collect(bool wait);                          // fetch finished time stamps
    bool running_ = false, gpu_ = false, sync_ = false, in_frame_ = false;
    uint64_t begin_ = 0, last_ = 0, until_ = 0;
    std::vector<size_t> open_;                        // open sections, innermost last
    std::vector<double> gaps_;                        // interval of the frames
    std::vector<Point> points_;
    Frame frame_;
    std::deque<Frame> waiting_;
    std::vector<GLuint> free_;
};

FrameBench& bench();   // the one measurement of the program

} // namespace sfa::remaster
