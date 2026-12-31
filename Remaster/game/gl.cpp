#include "gl.hpp"

#include <map>
#include <string_view>

namespace sfa::remaster::gl {
#define X(f) decltype(&::gl##f) f = nullptr;
SFA_GAME_GL_FUNCS(X)
#undef X

bool load() {
    bool ok = true;
#define X(f) f = reinterpret_cast<decltype(f)>(SDL_GL_GetProcAddress("gl" #f)); ok = ok && f;
    SFA_GAME_GL_FUNCS(X)
#undef X
    return ok;
}

static std::map<GLuint, std::map<std::string, GLint, std::less<>>> locations;

GLint location(GLuint program, const char* name) {
    auto& known = locations[program];
    if (const auto it = known.find(std::string_view(name)); it != known.end()) return it->second;
    return known.emplace(name, GetUniformLocation(program, name)).first->second;
}

static GLuint shader(GLenum kind, const char* src, std::string& err) {
    const GLuint s = CreateShader(kind);
    ShaderSource(s, 1, &src, nullptr);
    CompileShader(s);
    GLint ok = 0;
    GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {0};
        GetShaderInfoLog(s, sizeof log, nullptr, log);
        err = log;
        DeleteShader(s);
        return 0;
    }
    return s;
}

GLuint program(const char* vs, const char* fs, std::string& err) {
    const GLuint v = shader(GL_VERTEX_SHADER, vs, err);
    if (!v) return 0;
    const GLuint f = shader(GL_FRAGMENT_SHADER, fs, err);
    if (!f) return 0;
    const GLuint p = CreateProgram();
    locations.erase(p);   // number of a deleted program, used again
    AttachShader(p, v);
    AttachShader(p, f);
    LinkProgram(p);
    DeleteShader(v);
    DeleteShader(f);
    GLint ok = 0;
    GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {0};
        GetProgramInfoLog(p, sizeof log, nullptr, log);
        err = log;
        return 0;
    }
    return p;
}
} // namespace sfa::remaster::gl
