#include "frame_bench.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace sfa::remaster {

FrameBench& bench() {
    static FrameBench b;
    return b;
}

FrameBench::Span::Span(const char* name) {
    if (!bench().running()) return;
    if (bench().sync_) gl::Finish();
    id_ = bench().enter(name, SDL_GetTicksNS());
}
FrameBench::Span::~Span() {
    if (id_ < 0) return;
    if (bench().sync_) gl::Finish();
    bench().leave(id_, SDL_GetTicksNS());
}

FrameBench::Stats FrameBench::stats(std::vector<double> v) {
    if (v.empty()) return {};
    std::sort(v.begin(), v.end());
    const auto part = [&](double p) { return v[std::min(v.size() - 1, size_t(std::ceil(p * double(v.size()))) - 1)]; };
    return {std::accumulate(v.begin(), v.end(), 0.0) / double(v.size()), part(.95), part(.99), v.back()};
}

void FrameBench::start(double seconds, uint64_t now, bool gpu, bool sync) {
    if (gpu_) collect(true);   // remainder of an aborted measurement
    GLint bits = 0;
    if (gpu && !sync) gl::GetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    gpu_ = bits > 0;
    sync_ = sync;
    running_ = true;
    in_frame_ = false;
    begin_ = now; last_ = 0; until_ = now + uint64_t(seconds * 1e9);
    open_.clear();
    gaps_.clear(); points_.clear(); frame_ = {}; waiting_.clear();
}

size_t FrameBench::point(const std::string& name, int parent) {
    for (size_t i = 0; i < points_.size(); ++i) if (points_[i].name == name) return i;
    const size_t done = points_.empty() ? 0 : points_[0].cpu.size();   // appeared only later: 0 until then
    points_.push_back({name, parent, 0, std::vector<double>(done, 0.0), {}});
    if (gpu_) points_.back().gpu.assign(points_[0].gpu.size(), 0.0);
    return points_.size() - 1;
}

GLuint FrameBench::stamp() {
    if (!gpu_) return 0;
    if (free_.empty()) { free_.resize(32); gl::GenQueries(32, free_.data()); }
    const GLuint q = free_.back();
    free_.pop_back();
    gl::QueryCounter(q, GL_TIMESTAMP);
    return q;
}

void FrameBench::begin_frame(uint64_t now) {
    if (!running_) return;
    if (last_) gaps_.push_back(double(now - last_) / 1e6);
    last_ = now;
    in_frame_ = true;
}

int FrameBench::enter(const char* name, uint64_t now) {
    if (!running_ || !in_frame_) return -1;
    const size_t p = point(name, open_.empty() ? -1 : int(open_.back()));
    open_.push_back(p);
    frame_.spans.push_back({p, now, stamp(), 0});
    return int(frame_.spans.size()) - 1;
}

void FrameBench::leave(int span, uint64_t now) {
    if (!running_ || span < 0 || size_t(span) >= frame_.spans.size()) return;
    Open& o = frame_.spans[size_t(span)];
    points_[o.point].now += double(now - o.begin) / 1e6;
    o.q1 = stamp();
    open_.pop_back();
}

void FrameBench::add(const char* name, double ms) { if (running_) points_[point(name, -1)].now += ms; }

bool FrameBench::end_frame(uint64_t now) {
    if (!running_ || !in_frame_) return false;
    in_frame_ = false;
    for (Point& p : points_) { p.cpu.push_back(p.now); p.now = 0; }
    if (gpu_) {
        waiting_.push_back(std::move(frame_));
        collect(false);
    }
    frame_ = {};
    if (now < until_) return false;
    if (gpu_) collect(true);
    running_ = false;
    return true;
}

void FrameBench::collect(bool wait) {
    while (!waiting_.empty()) {
        Frame& f = waiting_.front();
        if (!wait && !f.spans.empty())   // the first (outermost) or the last section ends last
            for (const Open* o : {&f.spans.front(), &f.spans.back()}) {
                GLint ready = 0;
                gl::GetQueryObjectiv(o->q1, GL_QUERY_RESULT_AVAILABLE, &ready);
                if (!ready) return;
            }
        std::vector<double> sum(points_.size(), 0.0);
        for (const Open& o : f.spans) {
            GLuint64 a = 0, b = 0;
            gl::GetQueryObjectui64v(o.q0, GL_QUERY_RESULT, &a);
            gl::GetQueryObjectui64v(o.q1, GL_QUERY_RESULT, &b);
            if (b > a) sum[o.point] += double(b - a) / 1e6;
            free_.push_back(o.q0); free_.push_back(o.q1);
        }
        for (size_t i = 0; i < points_.size(); ++i) points_[i].gpu.push_back(sum[i]);
        waiting_.pop_front();
    }
}

std::vector<std::string> FrameBench::report() {
    std::vector<std::string> out;
    char b[200];
    const Stats g = stats(gaps_);
    std::snprintf(b, sizeof b, "measurement: %.1f s, %zu frames, %.1f frames/s on average", double(last_ - begin_) / 1e9, gaps_.size() + 1, g.mean > 0 ? 1000 / g.mean : 0);
    out.push_back(b);
    std::snprintf(b, sizeof b, "frame interval ms: mean %.2f, 95 %% up to %.2f, 99 %% up to %.2f, longest %.2f; over 20 ms: %d, over 40 ms: %d", g.mean, g.p95, g.p99, g.max,
                  int(std::count_if(gaps_.begin(), gaps_.end(), [](double x) { return x > 20; })), int(std::count_if(gaps_.begin(), gaps_.end(), [](double x) { return x > 40; })));
    out.push_back(b);
    if (sync_) out.push_back("with waiting: every section contains its work on the graphics card, the frame rate is lower than usual");
    out.push_back(gpu_ ? "ms per frame      processor:   mean   95 %    max | graphics card: mean   95 %    max" : "ms per frame      processor:   mean   95 %    max | graphics card: no timestamps");
    const auto print = [&](const auto& self, int parent, size_t depth) -> void {   // sub sections below their parent section
        for (size_t i = 0; i < points_.size(); ++i) {
            const Point& p = points_[i];
            if (p.parent != parent) continue;
            const Stats c = stats(p.cpu), u = stats(p.gpu);
            std::string name = std::string(depth * 2, ' ') + p.name;
            size_t width = 0;
            for (const char ch : name) width += (static_cast<unsigned char>(ch) & 0xc0) != 0x80;   // UTF-8: characters instead of bytes
            name.append(width < 28 ? 28 - width : 0, ' ');
            std::snprintf(b, sizeof b, "%7.2f %6.2f %6.2f", c.mean, c.p95, c.max);
            std::string line = name + b;
            if (gpu_ && u.max > 0) { std::snprintf(b, sizeof b, " |             %7.2f %6.2f %6.2f", u.mean, u.p95, u.max); line += b; }
            out.push_back(line);
            self(self, int(i), depth + 1);
        }
    };
    print(print, -1, 0);
    return out;
}

} // namespace sfa::remaster
