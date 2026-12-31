#version 330 core
in vec2 v_uv; in float v_w;
uniform int u_kind; uniform vec3 u_color, u_shell, u_core; uniform vec2 u_axis; uniform vec3 u_from, u_to; uniform float u_time, u_age, u_seed, u_len, u_half, u_strength, u_bias, u_fcoef;
uniform mat4 u_proj; uniform int u_fog; uniform float u_fog_max, u_fog_far;
out vec4 o_col;
float h1(float n) { return fract(sin(n * 127.1 + 3.7) * 43758.5453); }
float hs(float n) { n = fract(n * 0.1031); n *= n + 33.33; n *= n + n; return fract(n); }   // without sine: equally good on every card also for large numbers
float h3(vec3 p) { p = fract(p * 0.1031); p += dot(p, p.zyx + 31.32); return fract((p.x + p.y) * p.z); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(h3(i), h3(i + vec3(1,0,0)), f.x), mix(h3(i + vec3(0,1,0)), h3(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(h3(i + vec3(0,0,1)), h3(i + vec3(1,0,1)), f.x), mix(h3(i + vec3(0,1,1)), h3(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p) { return noise(p) * 0.5 + noise(p * 2.03 + 7.1) * 0.27 + noise(p * 4.1 + 13.7) * 0.15 + noise(p * 8.3 + 2.9) * 0.08; }
vec3 fire(float t) {   // embers 0–1: dark red, orange, yellow, white
    return vec3(smoothstep(0.0, 0.45, t) * 1.6, pow(t, 1.9) * 1.25, pow(t, 4.5) * 1.1) * (0.4 + 5.0 * t * t);
}
// ray i of n, spread evenly over the sphere and rotated around a tilted axis: xy position of the tip in the picture (perspective,
// at most 1), z positive towards the viewer
vec3 ray3(int i, float n, float key, float reach) {
    float z = 1.0 - 2.0 * (float(i) + 0.2 + 0.6 * hs(key)) / n, ph = float(i) * 2.39996 + 0.9 * hs(key + 0.3), tilt = u_seed * 40.0;
    vec3 d = vec3(sqrt(max(1.0 - z * z, 0.0)) * vec2(cos(ph), sin(ph)), z), axis = vec3(0.92 * cos(tilt), 0.92 * sin(tilt), 0.392);
    d = d * cos(u_age) + cross(axis, d) * sin(u_age) + axis * dot(axis, d) * (1.0 - cos(u_age));
    return vec3(d.xy * reach * 0.88 / (1.0 - 0.42 * reach * d.z), d.z);
}
float jag(float x, float s) { float i = floor(x); return mix(hs(i + s), hs(i + 1.0 + s), x - i) - 0.5; }   // kinked line
float arc_path(float x, float s) { return jag(x / 95.0, s) * 34.0 + jag(x / 34.0, s + 400.0) * 15.0 + jag(x / 11.0, s + 900.0) * 5.0; }
void main() {
    if (u_fog != 0 && v_w > u_fog_far) discard;
    vec2 q = v_uv; float r = length(q);
    vec3 c = vec3(0.0); float a = 0.0;
    if (u_kind == 0 || u_kind == 1 || u_kind == 9) {   // beam: q.x 0–1 lengthwise, q.y −1…1 across
        float x = q.x * u_len, y = abs(q.y);
        if (u_kind == 1) {                       // disruptor as on the Bird of Prey in the film: one bolt, pointed at the back, round head in front, pale core
            float head = clamp((1.0 - q.x) * u_len / u_half / 1.5, 0.0, 1.0);
            float round = sqrt(max(1.0 - (1.0 - head) * (1.0 - head), 0.0004));
            float wide = (0.06 + 0.94 * pow(q.x, 0.8)) * 0.72;
            float s = q.y / wide; y = abs(s) / round;                                            // edge of the coat at 1
            float tail = smoothstep(0.0, 0.35, q.x), body = pow(smoothstep(1.35, 0.0, y), 1.6);
            float fibre = fbm(vec3(x * 0.010 - u_time * 9.0, s * 5.5, u_seed * 9.0));            // fine fibres lengthwise, running away backwards
            fibre = smoothstep(0.34, 0.70, fibre);
            c = u_color * u_color * body * (0.35 + 0.65 * fibre);                                // deep green coat
            c += u_color * exp(-y * y * 8.0) * (0.22 + 0.85 * fibre) * (0.35 + 0.85 * q.x);      // brighter hull
            c += mix(u_color, vec3(1.0), 0.30) * exp(-y * y * 45.0) * (0.12 + 0.5 * q.x + 2.2 * pow(q.x, 7.0));   // thin core, glaring only at the head
            c *= tail;
            c *= smoothstep(1.0, 0.7, abs(q.y));
        } else {
            float ends = smoothstep(0.0, 0.05, q.x) * smoothstep(0.0, 0.10, 1.0 - q.x);
            float flow = noise(vec3(x * 0.035 - u_time * 22.0, q.y * 1.5, u_seed));
            float core = exp(-y * y * 260.0), sheath = exp(-y * y * 34.0), halo = exp(-y * 5.0) * max(1.0 - y, 0.0);
            if (u_kind == 9) {                       // disruptor: slender pulses on a faint guide beam
                float p = fract(x / 100.0 + u_seed) * 2.0 - 1.0;
                float bolt = exp(-p * p * 7.0);
                core *= bolt; sheath *= 0.10 + bolt; halo *= 0.12 + 0.9 * bolt;
            }
            vec3 hot = mix(u_color, vec3(1.0), 0.45) * 2.6;
            c = hot * core + u_color * (sheath * (0.7 + 1.3 * flow) + halo * 0.16);
            if (u_kind == 0) {                       // phaser: pointed at the outlet, full after a quarter; coat, hull and core one colour each
                y /= mix(0.14, 1.0, smoothstep(0.0, clamp(u_len * 0.25, 60.0, 900.0), x)) * (0.3 + 0.7 * u_strength);
                float p = fract(x / 420.0 - u_time * 5.0 + u_seed);                                  // light pulses: bright head in front, long tail
                float pulse = pow(p, 2.2) * (1.0 - smoothstep(0.90, 0.99, p));
                float shimmer = 0.85 + 0.3 * noise(vec3(x * 0.05 - u_time * 40.0, q.y * 2.0, u_seed));
                c = u_color * exp(-y * y * 7.0) * 0.55 * max(1.0 - abs(q.y), 0.0)
                  + u_shell * exp(-y * y * 30.0) * (0.55 + 1.1 * pulse) * shimmer
                  + u_core * exp(-y * y * 170.0) * (0.35 + 3.2 * pulse);
                ends = smoothstep(0.0, 4.0, x) * smoothstep(0.0, 3.0, u_len - x);
            }
            c *= ends * u_strength;
        }
    } else if (u_kind == 2) {                    // light point (muzzle, impact)
        float g = exp(-r * r * 70.0) * 2.6 + exp(-r * 6.5) * 0.6;
        c = mix(u_color, vec3(1.0), exp(-r * r * 160.0) * 0.6) * g * pow(max(1.0 - r, 0.0), 2.0) * u_strength;
    } else if (u_kind == 3) {                    // torpedo: core, halo, slowly turning rays
        float ang = atan(q.y, q.x), spin = u_time * 1.7 + u_seed * 6.28;
        float flick = 0.85 + 0.3 * noise(vec3(u_time * 24.0, u_seed * 50.0, 0.0));
        float rays = pow(abs(cos(ang * 3.0 + spin)), 26.0) * exp(-r * 4.5) + pow(abs(cos(ang * 2.0 - spin * 0.7)), 40.0) * exp(-r * 3.4) * 0.8;
        float g = exp(-r * 7.5) * 1.2;
        c = u_color * (g + rays * 1.1) + mix(u_color, vec3(1.0), 0.75) * exp(-r * r * 420.0) * 5.0;
        c *= flick * pow(max(1.0 - r, 0.0), 1.5);
    } else if (u_kind == 4) {                    // plasma torpedo as in the original series: opaque cloud of embers, soft crimson edge, wandering yellow veins
        vec3 p = vec3(q * 1.6, u_seed * 40.0 + u_time * 0.9);
        float R = 0.74 + 0.15 * (noise(vec3(q / max(r, 0.001) * 1.9, u_seed * 40.0 + u_time * 1.3)) - 0.5) * smoothstep(0.0, 0.3, r) + 0.16 * (fbm(p * 2.2) - 0.5);
        float d = clamp((R - r) / 0.42, 0.0, 1.0); a = smoothstep(0.0, 0.5, d) * 0.94;
        vec2 w = vec2(fbm(p * 1.7 + 5.0), fbm(p * 1.7 + 19.0)) - 0.5;                            // distorts the veins
        float vein = 1.0 - abs(2.0 * fbm(vec3(q * 2.1 + w * 2.4, p.z * 1.4)) - 0.98);
        vein = pow(smoothstep(0.70, 1.0, vein), 1.6) * smoothstep(0.52, 0.10, r + 0.7 * (noise(p * 1.3 + 9.0) - 0.5));
        c = mix(vec3(0.30, 0.003, 0.016), vec3(0.72, 0.040, 0.010), smoothstep(0.35, 1.0, d) * (0.75 + 0.5 * noise(p * 2.0 + 3.0)));
        c = mix(c, vec3(1.05, 0.36, 0.03), vein) * a;
    } else if (u_kind == 5) {                    // tail: q.x 1 at the torpedo
        c = u_color * exp(-q.y * q.y * 9.0) * pow(clamp(q.x, 0.0, 1.0), 2.2) * 1.3 * (0.7 + 0.6 * noise(vec3(q.x * 9.0 - u_time * 14.0, q.y * 2.0, u_seed)));
    } else if (u_kind == 8) {                    // photon torpedo as in Star Trek II: embers, plus rays that jump with every film frame
        float shot = floor(u_time * 24.0) + u_seed * 977.0;
        c = u_core * exp(-r * r * 260.0) * 4.5 + u_shell * exp(-r * r * 60.0) * 1.1 + u_color * exp(-r * 7.0) * 0.5;
        for (int i = 0; i < 7; ++i) {
            float k = shot * 7.0 + float(i), an = (float(i) + 0.9 * h1(k)) * 0.8976, on = h1(k + 0.37);
            if (on < 0.35) continue;                                                             // three to six per frame
            float len = 0.35 + 0.6 * h1(k + 0.71), al = q.x * cos(an) + q.y * sin(an), ds = abs(q.y * cos(an) - q.x * sin(an));
            if (al < 0.0 || al > len) continue;
            float t = al / len, wide = 0.012 + 0.030 * sin(3.1416 * min(t * 1.1, 1.0));          // slender spindle
            c += mix(u_shell, u_color, t) * exp(-ds * ds / (wide * wide)) * pow(1.0 - t, 0.8) * (0.4 + on);
        }
        c *= (0.85 + 0.3 * h1(shot + 0.13)) * (1.0 - smoothstep(0.75, 1.0, r));
    } else if (u_kind == 10) {                   // torpedo of the D7 in Star Trek I: point of light in embers, straight wedges of rays reaching far beyond and rotating in space
        float px = fwidth(q.x) + fwidth(q.y), g = r * 2.1;
        c = u_core * (exp(-g * g * 800.0) * 7.0 + exp(-g * 22.0) * 1.5) + u_shell * exp(-g * 9.0) * 1.6 + u_color * exp(-g * g * 6.0) * 0.55;
        for (int i = 0; i < 11; ++i) {                                                           // rigid wreath of rays turning spatially around the core
            float k = float(i) + floor(u_seed * 311.0), fat = hs(k + 0.8);
            vec3 e = ray3(i, 11.0, k, 0.78 + 0.22 * hs(k + 0.4)); float len = max(length(e.xy), 0.02); vec2 dir = e.xy / len;
            float al = dot(q, dir), ds = abs(q.y * dir.x - q.x * dir.y);
            if (al < 0.0 || al > len) continue;
            float t = al / len, near = 1.0 + 0.55 * e.z, wide = max(0.0015 + t * (0.006 + 0.026 * fat * fat) * near, px * 0.5);   // wedge: hair fine at the point, wide outside
            float edge = 1.0 - smoothstep(wide * 0.55, wide + px * 0.5, ds);
            c += mix(u_core, u_shell, smoothstep(0.05, 0.75, t)) * edge * (1.0 - smoothstep(0.55, 1.0, t)) * (0.55 + 0.75 * fat) * (0.65 + 0.4 * e.z) * smoothstep(0.02, 0.25, len) * 1.15;
        }
        c *= 1.0 - smoothstep(0.9, 1.0, r);
    } else if (u_kind == 11) {                   // torpedo of the Bird of Prey in Star Trek VI: smaller, elongated body of embers in a deep red glow, many soft rays
        float turn = u_time * 0.5 + u_seed * 6.28, side = length(u_axis);
        vec2 ax = side > 0.05 ? u_axis / side : vec2(cos(turn), sin(turn));
        c = u_color * (exp(-r * r * 22.0) * 1.3 + exp(-r * 5.5) * 0.55);
        for (int i = 0; i < 18; ++i) {
            float k = float(i) + u_seed * 173.0, big = i == 0 || i == 7 ? 1.0 : 0.0;                   // two of them long and strong
            vec3 e = ray3(i, 18.0, k, mix(0.45 + 0.30 * hs(k + 0.3), 1.0, big)); float len = max(length(e.xy), 0.02); vec2 dir = e.xy / len;
            float al = dot(q, dir), ds = q.y * dir.x - q.x * dir.y;
            if (al < 0.0 || al > len) continue;
            float wide = 0.010 + al * mix(0.030, 0.045, big), t = al / len, flick = 0.7 + 0.6 * noise(vec3(u_time * 9.0, k, al * 5.0));
            c += u_shell * exp(-ds * ds / (wide * wide)) * smoothstep(0.02, 0.14, al) * (1.0 - t) * (0.35 + 0.65 * hs(k + 0.6) + 0.5 * big) * flick * 0.8;
        }
        vec2 b = vec2(dot(q, ax), q.y * ax.x - q.x * ax.y);                                      // body along the flight direction, short seen from the front
        float body = length(max(abs(b) - vec2(mix(0.012, 0.045, side), 0.010), 0.0));
        c += u_core * (smoothstep(0.022, 0.0, body) * 5.0 + exp(-body * body * 1100.0) * 1.2);
        c *= pow(max(1.0 - r * r, 0.0), 1.5);
    } else if (u_kind == 12) {                   // torpedo of the Bird of Prey in Star Trek III: blue white head with discharges, yellow tail of fire, green spikes
        float shot = mod(floor(u_time * 24.0) + floor(u_seed * 977.0), 991.0), side = length(u_axis);
        vec2 ax = side > 0.02 ? u_axis / side : vec2(1.0, 0.0);
        float al = -dot(q, ax), ds = q.y * ax.x - q.x * ax.y, len = 0.10 + 0.85 * side;
        if (al > -0.10 && al < len) {                                                            // tail against the flight direction
            float t = clamp(al / len, 0.0, 1.0), wide = 0.125 * pow(1.0 - t, 0.7) * smoothstep(-0.10, 0.03, al) + 0.002, s = ds / wide;
            float fibre = 0.55 + 0.9 * noise(vec3(al * 9.0 + u_time * 30.0, ds * 60.0, u_seed * 9.0));
            c += u_shell * exp(-s * s * 1.6) * (0.35 + 1.5 * (1.0 - t)) * fibre + mix(u_shell, vec3(1.0), 0.8) * exp(-s * s * 5.0) * pow(1.0 - t, 2.0) * 2.2;
            c += u_color * exp(-s * s * 0.45) * 0.22 * (1.0 - t);
        }
        vec2 h = q - ax * 0.05 * side; float hr = length(h);                                     // head with flashes that jump with every film frame
        vec3 np = vec3(h * 9.0, hs(shot) * 90.0);
        float arc = 1.0 - abs(2.0 * (noise(np) * 0.62 + noise(np * 2.3 + 4.0) * 0.38) - 1.0);
        float zone = smoothstep(0.30, 0.10, hr + 0.10 * (hs(shot + 0.3) - 0.5));
        c += mix(u_core, vec3(1.0), 0.5) * pow(arc, 22.0) * zone * 3.5 + u_core * (pow(arc, 5.0) * zone * 0.7 + exp(-hr * 13.0) * 0.9);
        c += mix(u_core, vec3(1.0), 0.75) * exp(-hr * hr * 230.0) * 4.0;
        for (int i = 0; i < 6; ++i) {                                                            // spikes
            float k = shot * 6.0 + float(i), an = (float(i) + 0.9 * hs(k)) * 1.0472, on = hs(k + 0.37);
            if (on < 0.25) continue;
            float reach = 0.40 + 0.58 * hs(k + 0.71), along = q.x * cos(an) + q.y * sin(an), off = q.y * cos(an) - q.x * sin(an);
            if (along < 0.0 || along > reach) continue;
            float t = along / reach, wide = (0.012 + 0.024 * hs(k + 0.5)) * (1.0 - 0.6 * t);
            c += u_color * exp(-off * off / (wide * wide)) * pow(1.0 - t, 0.8) * (0.7 + on) * 1.7;
        }
        c *= 1.0 - smoothstep(0.85, 1.0, r);
    } else if (u_kind == 13) {                   // high voltage: straight, strong beam around which discharges jumping with every film frame flicker
        float x = q.x * u_len, y = q.y * u_half, px = fwidth(y), shot = mod(floor(u_time * 24.0) + floor(u_seed * 977.0), 991.0) * 37.0;
        float ends = min(smoothstep(0.0, 120.0, x), smoothstep(0.0, 120.0, u_len - x));
        float wide = mix(0.35, 1.0, smoothstep(0.0, 160.0, x)) * (0.3 + 0.7 * u_strength) * (0.94 + 0.12 * hs(shot + 3.0));   // pointed at the outlet
        float w1 = max(2.0 * wide, px * 0.8), w2 = max(5.5 * wide, px), surge = noise(vec3(x * 0.014 - u_time * 18.0, u_seed * 9.0, 0.0));   // surges run to the target
        c = u_core * exp(-y * y / (w1 * w1)) * (1.3 + 1.6 * surge) + u_shell * exp(-y * y / (w2 * w2)) * (0.8 + 0.7 * surge) + u_color * exp(-abs(y) / (7.0 * wide)) * 0.45;
        for (int i = 0; i < 2; ++i) {                                                                                  // two discharges that leave the beam and return
            float k = shot + 131.0 * float(i), lift = smoothstep(0.38, 0.62, noise(vec3(x * 0.011, k, 4.0))) * ends;
            float path = arc_path(x, k) * 0.62 * lift, slope = (arc_path(x + 1.0, k) - arc_path(x - 1.0, k)) * 0.31 * lift;
            float d = (y - path) / sqrt(1.0 + slope * slope), w = max(0.9, px * 0.7);
            c += (mix(u_shell, u_core, 0.6) * exp(-d * d / (w * w)) * 1.7 + u_color * exp(-abs(d) / 3.0) * 0.35) * lift;
        }
        for (int i = -1; i <= 1; ++i) {                                                                                // branches ending in the void
            float cell = floor(x / 130.0) + float(i), k = cell * 3.0 + shot + 50.0, x0 = (cell + hs(k)) * 130.0, len = 40.0 + 65.0 * hs(k + 1.0), t = (x - x0) / len;
            if (t < 0.0 || t > 1.0 || hs(k + 2.0) < 0.45) continue;
            float e0 = min(smoothstep(0.0, 120.0, x0), smoothstep(0.0, 120.0, u_len - x0)), way = hs(k + 0.5) < 0.5 ? -1.0 : 1.0;
            float b = y - way * t * (12.0 + 18.0 * hs(k + 1.5)) * e0 - jag(x / 13.0, k) * 11.0 * min(t * 4.0, 1.0) * e0, w = max(0.8, px * 0.7);
            c += (mix(u_core, u_shell, t) * exp(-b * b / (w * w)) * 1.5 + u_color * exp(-abs(b) / 3.0) * 0.35) * (1.0 - t) * e0;
        }
        c *= pow(1.0 - q.y * q.y, 2.0) * smoothstep(0.0, 4.0, x) * smoothstep(0.0, 3.0, u_len - x) * u_strength;
    } else if (u_kind == 14) {                   // needle beam: thin thread, around it rings that wander to the target and contract before it
        float x = q.x * u_len, y = q.y * u_half, px = fwidth(y);
        vec3 dir = (u_to - u_from) / max(u_len, 0.001), eye = normalize(u_from + dir * x);
        float along = dot(eye, dir), across = max(sqrt(max(1.0 - along * along, 0.0)), 0.02), flat_ = max(abs(along), 0.10);   // rings in space: narrow from the side, round from the front
        float w1 = max(1.3, px * 0.8), w2 = max(4.0, px);
        c = u_core * exp(-y * y / (w1 * w1)) * 2.4 + u_shell * exp(-y * y / (w2 * w2)) * (0.45 + 0.5 * noise(vec3(x * 0.03 - u_time * 30.0, u_seed * 9.0, 0.0))) * (1.0 - q.y * q.y) + u_color * exp(-abs(y) / 4.0) * 0.16 * pow(1.0 - q.y * q.y, 2.0);
        float run = u_time * 7.0 + u_seed, base = floor(x / 70.0 - run);
        for (int i = -2; i <= 3; ++i) {
            float n = base + float(i), xc = (n + run) * 70.0;
            if (xc < 0.0 || xc > u_len) continue;
            float R = u_half * 0.80 * smoothstep(0.0, 170.0, xc) * smoothstep(0.0, 260.0, u_len - xc) * (mod(n, 3.0) < 0.5 ? 1.0 : 0.62) * (0.4 + 0.6 * u_strength) + 1.5;
            vec2 p = vec2((x - xc) * across, y), g = vec2(p.x / flat_, p.y); float l = max(length(g), 0.001);
            float d = (l - R) * l / max(length(vec2(g.x / flat_, g.y)), 0.001), wr = max(1.3, px * 0.8);
            float front = (x - xc) * along < 0.0 ? 1.0 : 0.55;                                                         // front half brighter
            float turn = atan(g.y, g.x) + (mod(n, 2.0) < 0.5 ? 1.0 : -1.0) * u_time * 9.0 + n * 2.4;                    // open: two arcs running around, neighbours in opposite directions
            front *= 0.10 + 0.90 * pow(0.5 + 0.5 * cos(turn * 2.0), 1.4);
            c += (mix(u_shell, u_core, 0.35) * exp(-d * d / (wr * wr)) * 1.9 + u_color * exp(-abs(d) / 1.6) * 0.32 * (1.0 - q.y * q.y)) * front;
            c += u_core * exp(-dot(p, p) / 9.0) * 1.3;                                                                // knot of light in the middle of the ring
        }
        c *= smoothstep(1.0, 0.85, abs(q.y)) * smoothstep(0.0, 4.0, x) * smoothstep(0.0, 3.0, u_len - x) * u_strength;
    } else {                                     // explosion (6) and hull hit of the phaser (7)
        q *= 1.7; r = length(q);
        float t = u_age, big = u_kind == 6 ? 1.0 : 0.0;
        float R = (0.22 + 0.62 * (1.0 - exp(-5.0 * t))) * mix(0.55, 1.0, big);
        if (r < R * 1.35) {
            float z = sqrt(max(R * R * 1.82 - r * r, 0.0));
            vec3 p = vec3(q, z) / R;
            float n = fbm(p * 2.3 + vec3(u_seed * 31.0, u_seed * 17.0, -t * 2.2)), n2 = fbm(p * 5.5 + vec3(0.0, -t * 3.0, u_seed * 11.0));
            float d = clamp((1.0 - r / R) * 1.5 + (n - 0.5) * 1.7, 0.0, 1.0);
            float fade = 1.0 - smoothstep(0.55, 1.0, t);
            float heat = clamp(d * (1.15 - t * 1.25) + (n2 - 0.45) * 0.7 * d, 0.0, 1.0);
            c += fire(heat) * d * fade * mix(0.5, 1.0, big);
            a = d * smoothstep(0.08, 0.45, t) * 0.75 * fade * big;   // smoke
            c += vec3(0.020, 0.017, 0.015) * a;
        }
        c += vec3(1.0, 0.86, 0.62) * exp(-r * 5.0) * exp(-t * 15.0) * 7.0;                      // flash
        if (big > 0.0) {                                                                         // shock wave: torn front, differently fast and bright in every direction
            float w = u_seed * 6.28; vec2 e = mat2(cos(w), -sin(w), sin(w), cos(w)) * q;
            e.y /= 0.35 + 0.45 * h1(u_seed * 91.0);
            float rr = length(e); vec2 u = e / max(rr, 1e-3);
            float lobes = noise(vec3(u * 1.5 + 5.0, u_seed * 57.0));
            vec2 curl = vec2(noise(vec3(e * 3.0, u_seed * 19.0 + t)), noise(vec3(e * 3.0 + 8.0, u_seed * 29.0 - t))) - 0.5;
            float k = (0.20 + 1.35 * (1.0 - exp(-2.8 * t))) * (0.55 + 0.75 * lobes), x = rr - k + 0.45 * curl.x * (0.4 + t);
            float gas = fbm(vec3(e * 3.2 / (0.5 + t) + curl * 1.6, u_seed * 40.0 + t * 0.8));                    // wisps, expanding with it
            float front = x > 0.0 ? exp(-x * x / (0.002 + 0.02 * t)) : exp(x / (0.07 + 0.35 * t));
            float gap = smoothstep(0.34, 0.68, noise(vec3(u * 1.9 + 2.0, u_seed * 83.0 + t * 0.6)));             // wide pieces stay dark
            float glow = front * gap * pow(smoothstep(0.30, 0.78, gas), 1.6) * exp(-t * 3.6);
            c += mix(vec3(0.75, 0.16, 0.03), vec3(1.5, 0.80, 0.36), clamp(glow * 1.6, 0.0, 1.0)) * glow * 3.0;
        }
        for (int i = 0; i < 30; ++i) {                                                           // sparks: a few coarse, many fine
            float k = float(i) + u_seed * 100.0, an = h1(k) * 6.2832, sp = 0.45 + 1.15 * h1(k + 40.0);
            vec2 dir = vec2(cos(an), sin(an));
            float head = sp * (1.0 - exp(-3.2 * t)), size = pow(h1(k + 71.0), 3.0), tail = max(head - (0.05 + 0.30 * h1(k + 23.0)) * (1.0 - t), 0.0);
            float al = clamp(dot(q, dir), tail, head), ds = length(q - dir * al), along = (al - tail) / max(head - tail, 1e-3);
            c += vec3(1.0, 0.62, 0.25) * exp(-ds * ds * mix(42000.0, 6500.0, size)) * along * along * pow(max(1.0 - t * (0.9 + 0.9 * h1(k + 9.0)), 0.0), 1.5) * mix(3.0, 9.0, size);
        }
        float edge = 1.0 - smoothstep(0.5, 1.7, r); c *= edge * edge * u_strength; a *= edge * u_strength;
    }
    if (max(c.r, max(c.g, c.b)) < 0.000004 && a < 0.002) discard;
    if (u_fog != 0) { float f = 1.0 - clamp(1.0 - 128.0 / max(v_w, 1.0), 0.0, 1.0) * u_fog_max; c *= f; a *= f; }
    o_col = vec4(c, a);
    float w = max(v_w - u_bias, 0.5);            // lies a little closer than the picture, so that the hull does not cut through it
    if (u_fcoef > 0.0) gl_FragDepth = log2(max(1e-6, 1.0 + w)) * u_fcoef * 0.5;
    else gl_FragDepth = 0.5 - 0.5 * u_proj[2][2] + 0.5 * u_proj[3][2] / w;
}
