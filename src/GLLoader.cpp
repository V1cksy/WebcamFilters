#include "GLLoader.h"
#include <iostream>

namespace gl {

PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
PFNGLGENBUFFERSPROC GenBuffers = nullptr;
PFNGLBINDBUFFERPROC BindBuffer = nullptr;
PFNGLBUFFERDATAPROC BufferData = nullptr;
PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
PFNGLCREATESHADERPROC CreateShader = nullptr;
PFNGLSHADERSOURCEPROC ShaderSource = nullptr;
PFNGLCOMPILESHADERPROC CompileShader = nullptr;
PFNGLGETSHADERIVPROC GetShaderiv = nullptr;
PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = nullptr;
PFNGLDELETESHADERPROC DeleteShader = nullptr;
PFNGLCREATEPROGRAMPROC CreateProgram = nullptr;
PFNGLATTACHSHADERPROC AttachShader = nullptr;
PFNGLLINKPROGRAMPROC LinkProgram = nullptr;
PFNGLGETPROGRAMIVPROC GetProgramiv = nullptr;
PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = nullptr;
PFNGLUSEPROGRAMPROC UseProgram = nullptr;
PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
PFNGLUNIFORM1IPROC Uniform1i = nullptr;
PFNGLUNIFORM1FPROC Uniform1f = nullptr;
PFNGLUNIFORM2FPROC Uniform2f = nullptr;
PFNGLUNIFORM3FPROC Uniform3f = nullptr;
PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv = nullptr;
PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
PFNGLGENFRAMEBUFFERSPROC GenFramebuffers = nullptr;
PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D = nullptr;
PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = nullptr;
PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers = nullptr;
PFNGLGENRENDERBUFFERSPROC GenRenderbuffers = nullptr;
PFNGLBINDRENDERBUFFERPROC BindRenderbuffer = nullptr;
PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage = nullptr;
PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer = nullptr;
PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers = nullptr;

template <typename T>
static bool LoadSymbol(T& fn, const char* name) {
    fn = reinterpret_cast<T>(glfwGetProcAddress(name));
    if (!fn) {
        std::cerr << "[OpenGL] Error cargando funcion: " << name << "\n";
        return false;
    }
    return true;
}

bool LoadFunctions() {
    bool ok = true;
    ok &= LoadSymbol(GenVertexArrays, "glGenVertexArrays");
    ok &= LoadSymbol(BindVertexArray, "glBindVertexArray");
    ok &= LoadSymbol(DeleteVertexArrays, "glDeleteVertexArrays");
    ok &= LoadSymbol(GenBuffers, "glGenBuffers");
    ok &= LoadSymbol(BindBuffer, "glBindBuffer");
    ok &= LoadSymbol(BufferData, "glBufferData");
    ok &= LoadSymbol(DeleteBuffers, "glDeleteBuffers");
    ok &= LoadSymbol(VertexAttribPointer, "glVertexAttribPointer");
    ok &= LoadSymbol(EnableVertexAttribArray, "glEnableVertexAttribArray");
    ok &= LoadSymbol(CreateShader, "glCreateShader");
    ok &= LoadSymbol(ShaderSource, "glShaderSource");
    ok &= LoadSymbol(CompileShader, "glCompileShader");
    ok &= LoadSymbol(GetShaderiv, "glGetShaderiv");
    ok &= LoadSymbol(GetShaderInfoLog, "glGetShaderInfoLog");
    ok &= LoadSymbol(DeleteShader, "glDeleteShader");
    ok &= LoadSymbol(CreateProgram, "glCreateProgram");
    ok &= LoadSymbol(AttachShader, "glAttachShader");
    ok &= LoadSymbol(LinkProgram, "glLinkProgram");
    ok &= LoadSymbol(GetProgramiv, "glGetProgramiv");
    ok &= LoadSymbol(GetProgramInfoLog, "glGetProgramInfoLog");
    ok &= LoadSymbol(UseProgram, "glUseProgram");
    ok &= LoadSymbol(DeleteProgram, "glDeleteProgram");
    ok &= LoadSymbol(GetUniformLocation, "glGetUniformLocation");
    ok &= LoadSymbol(Uniform1i, "glUniform1i");
    ok &= LoadSymbol(Uniform1f, "glUniform1f");
    ok &= LoadSymbol(Uniform2f, "glUniform2f");
    ok &= LoadSymbol(Uniform3f, "glUniform3f");
    ok &= LoadSymbol(UniformMatrix4fv, "glUniformMatrix4fv");
    ok &= LoadSymbol(ActiveTexture, "glActiveTexture");
    ok &= LoadSymbol(GenFramebuffers, "glGenFramebuffers");
    ok &= LoadSymbol(BindFramebuffer, "glBindFramebuffer");
    ok &= LoadSymbol(FramebufferTexture2D, "glFramebufferTexture2D");
    ok &= LoadSymbol(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ok &= LoadSymbol(DeleteFramebuffers, "glDeleteFramebuffers");
    ok &= LoadSymbol(GenRenderbuffers, "glGenRenderbuffers");
    ok &= LoadSymbol(BindRenderbuffer, "glBindRenderbuffer");
    ok &= LoadSymbol(RenderbufferStorage, "glRenderbufferStorage");
    ok &= LoadSymbol(FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    ok &= LoadSymbol(DeleteRenderbuffers, "glDeleteRenderbuffers");
    return ok;
}

} // namespace gl
