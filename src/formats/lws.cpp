#include "formats/lws.hpp"

#include <cstdlib>
#include <string>
#include <sstream>

namespace sfa::formats {

std::string LwsObject::file() const {
    auto cut = path.find_last_of("\\/");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

Lws parse_lws(const std::string& text) {
    Lws s;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.compare(0, 4, "LWSC") != 0) throw FormatError("not an LWS file");
    int motion_state = 0;   // 0 = off, 1 = after "ObjectMotion", 2 = channel count read, 3 = reading key frames
    int keys_left = 0;      // keys of the motion still to be read
    bool first_key = false; // first key = initial pose
    bool value_line = true; // key = value line (9 values) + curve line (frame lin tens cont bias)
    float x[9] = {};
    auto num = [&](const char* key) { return line.compare(0, std::char_traits<char>::length(key), key) == 0 ? std::atoi(line.c_str() + std::char_traits<char>::length(key)) : 0; };
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t a = 0;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t')) ++a;
        line = line.substr(a);
        if (line.empty()) continue;   // the original skips blank lines (0x43f990 loops)
        const bool load = line.compare(0, 11, "LoadObject ") == 0, add_null = line.compare(0, 14, "AddNullObject ") == 0;
        if (load || add_null) { s.objects.push_back({}); s.objects.back().path = line.substr(load ? 11 : 14); s.objects.back().null = add_null; motion_state = 0; }
        else if (line.compare(0, 11, "FirstFrame ") == 0) s.first_frame = num("FirstFrame ");
        else if (line.compare(0, 10, "LastFrame ") == 0) s.last_frame = num("LastFrame ");
        else if (line.compare(0, 16, "FramesPerSecond ") == 0) s.fps = num("FramesPerSecond ");
        else if (line.compare(0, 13, "ObjectMotion ") == 0) { motion_state = s.objects.empty() ? 0 : 1; first_key = true; }
        else if (line.compare(0, 13, "ParentObject ") == 0 && !s.objects.empty()) s.objects.back().parent = std::atoi(line.c_str() + 13);
        else if (line.compare(0, 11, "PivotPoint ") == 0 && !s.objects.empty()) {   // 0x43f81e, same divisor as the position
            std::istringstream v(line.substr(11));
            auto& pv = s.objects.back().pivot;
            v >> pv[0] >> pv[1] >> pv[2];
        }
        else if (motion_state == 1) motion_state = 2;       // channel count (9)
        else if (motion_state == 2) { keys_left = std::atoi(line.c_str()); value_line = true; motion_state = keys_left > 0 ? 3 : 0; }
        else if (motion_state == 3) {
            auto& o = s.objects.back();
            std::istringstream v(line);
            if (value_line) {
                for (float& f : x) f = 0;
                x[6] = x[7] = x[8] = 1;
                for (float& f : x) v >> f;
                if (first_key) {   // first pose
                    first_key = false;
                    o.pos = {x[0], x[1], x[2]}; o.hpb = {x[3], x[4], x[5]}; o.scale = {x[6], x[7], x[8]};
                }
            } else {
                int frame = 0;
                v >> frame;
                const int n = s.frame_count();
                if (n > 0 && frame >= s.first_frame && frame <= s.last_frame) {   // only keys within the frame range (0x43f69f–0x43f6af)
                    if (o.frames.size() < size_t(n)) o.frames.resize(size_t(n));
                    o.frames[size_t(frame - s.first_frame)] = {{x[0], x[1], x[2]}, {x[3], x[4], x[5]}};
                    if (frame == s.first_frame) { o.pos = {x[0], x[1], x[2]}; o.hpb = {x[3], x[4], x[5]}; }   // initial pose = frame 0
                }
                if (--keys_left <= 0) motion_state = 0;
            }
            value_line = !value_line;
        }
    }
    return s;
}

} // namespace sfa::formats
