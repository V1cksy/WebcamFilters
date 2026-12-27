#include "Shader.h"
#include <fstream>
#include <sstream>
#include <iostream>
#include <glm/gtc/type_ptr.hpp>

Shader::~Shader() {
    if (m_programId != 0) {
        gl::DeleteProgram(m_programId);
    }
}

std::string Shader::ReadFile(const std::string& path) {
    std::ifstream file(path, std::ios::in);
    if (!file.is_open()) {
        std::cerr << "[Shader] No se pudo abrir el archivo: " << path << "\n";
        return "";
    }
    std::stringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

GLuint Shader::CompileStage(GLenum type, const std::string& source, const std::string& label) {
    GLuint shader = gl::CreateShader(type);
    const char* srcPtr = source.c_str();
    gl::ShaderSource(shader, 1, &srcPtr, nullptr);
    gl::CompileShader(shader);

    GLint success = 0;
    gl::GetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char infoLog[1024];
        gl::GetShaderInfoLog(shader, sizeof(infoLog), nullptr, infoLog);
        std::cerr << "[Shader] Error compilando " << label << ":\n" << infoLog << "\n";
        gl::DeleteShader(shader);
        return 0;
    }
    return shader;
}

bool Shader::LoadFromFiles(const std::string& vertexPath, const std::string& fragmentPath) {
    std::string vertCode = ReadFile(vertexPath);
    std::string fragCode = ReadFile(fragmentPath);
    if (vertCode.empty() || fragCode.empty()) {
        return false;
    }

    GLuint vert = CompileStage(GL_VERTEX_SHADER, vertCode, vertexPath);
    GLuint frag = CompileStage(GL_FRAGMENT_SHADER, fragCode, fragmentPath);
    if (vert == 0 || frag == 0) {
        if (vert) gl::DeleteShader(vert);
        if (frag) gl::DeleteShader(frag);
        return false;
    }

    GLuint program = gl::CreateProgram();
    gl::AttachShader(program, vert);
    gl::AttachShader(program, frag);
    gl::LinkProgram(program);

    gl::DeleteShader(vert);
    gl::DeleteShader(frag);

    GLint linked = 0;
    gl::GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char infoLog[1024];
        gl::GetProgramInfoLog(program, sizeof(infoLog), nullptr, infoLog);
        std::cerr << "[Shader] Error enlazando programa:\n" << infoLog << "\n";
        gl::DeleteProgram(program);
        return false;
    }

    if (m_programId != 0) {
        gl::DeleteProgram(m_programId);
    }
    m_programId = program;
    return true;
}

void Shader::Use() const {
    gl::UseProgram(m_programId);
}

void Shader::SetInt(const std::string& name, int value) const {
    gl::Uniform1i(gl::GetUniformLocation(m_programId, name.c_str()), value);
}

void Shader::SetFloat(const std::string& name, float value) const {
    gl::Uniform1f(gl::GetUniformLocation(m_programId, name.c_str()), value);
}

void Shader::SetVec2(const std::string& name, const glm::vec2& value) const {
    gl::Uniform2f(gl::GetUniformLocation(m_programId, name.c_str()), value.x, value.y);
}

void Shader::SetVec3(const std::string& name, const glm::vec3& value) const {
    gl::Uniform3f(gl::GetUniformLocation(m_programId, name.c_str()), value.x, value.y, value.z);
}

void Shader::SetMat4(const std::string& name, const glm::mat4& mat) const {
    gl::UniformMatrix4fv(gl::GetUniformLocation(m_programId, name.c_str()), 1, GL_FALSE, glm::value_ptr(mat));
}
