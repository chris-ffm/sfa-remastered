#pragma once
// OpenGL 3.3 core for the remaster rendering: functions loaded through SDL (no linking against libGL/OpenGL.framework).
// All GL calls of the game go through this namespace, so that a later change of the graphics interface stays manageable.
#define GL_GLEXT_PROTOTYPES
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#ifdef _WIN32   // macros from windows.h, ordinary names for us
#undef near
#undef far
#undef min
#undef max
#endif

#include <string>

#define SFA_GAME_GL_FUNCS(X)                                                                                                             \
    X(Clear) X(ClearColor) X(Viewport) X(Enable) X(Disable) X(GetError) X(GetString) X(CreateShader) X(ShaderSource) X(CompileShader) \
    X(GetShaderiv) X(GetShaderInfoLog) X(CreateProgram) X(AttachShader) X(LinkProgram) X(GetProgramiv) X(GetProgramInfoLog)         \
    X(UseProgram) X(GetUniformLocation) X(Uniform1i) X(Uniform1f) X(Uniform1fv) X(Uniform2f) X(Uniform2fv) X(Uniform3f) X(Uniform4f) X(UniformMatrix3fv) X(UniformMatrix4fv)       \
    X(GenVertexArrays) X(BindVertexArray) X(GenBuffers) X(BindBuffer) X(BufferData) X(EnableVertexAttribArray)                      \
    X(VertexAttribPointer) X(DrawArrays) X(GenTextures) X(BindTexture) X(TexImage2D) X(TexSubImage2D) X(TexParameteri)            \
    X(ActiveTexture) X(BlendFunc) X(BlendFuncSeparate) X(DepthFunc) X(DepthMask) X(ReadPixels) X(PixelStorei) X(DeleteTextures) X(Scissor)             \
    X(GenerateMipmap) X(DeleteShader) X(DeleteBuffers) X(DeleteVertexArrays) X(GenFramebuffers) X(BindFramebuffer)            \
    X(FramebufferTexture2D) X(GenRenderbuffers) X(BindRenderbuffer) X(RenderbufferStorage) X(FramebufferRenderbuffer)           \
    X(CheckFramebufferStatus) X(DeleteRenderbuffers) X(DeleteFramebuffers) X(RenderbufferStorageMultisample) X(BlitFramebuffer) X(DrawBuffers)      \
    X(GetIntegerv) X(CopyTexSubImage2D) X(Finish) X(GenQueries) X(QueryCounter) X(GetQueryiv) X(GetQueryObjectiv) X(GetQueryObjectui64v)

namespace sfa::remaster::gl {
#define X(f) extern decltype(&::gl##f) f;
SFA_GAME_GL_FUNCS(X)
#undef X
bool load();
// program from vertex and fragment source (GLSL 330 core); 0 on error, message in err
GLuint program(const char* vs, const char* fs, std::string& err);
// GetUniformLocation, remembered per program: asking the driver again for every drawing costs noticeable time
GLint location(GLuint program, const char* name);
} // namespace sfa::remaster::gl
