#pragma once
#include <glad/glad.h>
#include <windows.h>
#pragma comment(lib, "user32.lib")

#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include <vector>
#include <cmath>
#include <cctype>

#if defined(__has_include)
#  if __has_include(<glm/glm.hpp>)
#    include <glm/glm.hpp>
#    include <glm/gtc/matrix_transform.hpp>
#    include <glm/gtc/type_ptr.hpp>
#  else
#    include <glm.hpp>
#    include <gtc/matrix_transform.hpp>
#    include <gtc/type_ptr.hpp>
#  endif
#else
#  include <glm/glm.hpp>
#  include <glm/gtc/matrix_transform.hpp>
#  include <glm/gtc/type_ptr.hpp>
#endif

inline void brFatal(const std::string& msg) {
    std::cerr << "[Backrooms] " << msg << std::endl;
    MessageBoxA(nullptr, msg.c_str(), "Backrooms 启动失败", MB_OK | MB_ICONERROR);
}
inline std::string brExeDir() {
    char buf[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf);
    size_t k = p.find_last_of("\\/");
    return (k == std::string::npos) ? std::string("") : p.substr(0, k + 1);
}
inline std::string brCwd() {
    char buf[MAX_PATH] = { 0 };
    GetCurrentDirectoryA(MAX_PATH, buf);
    return std::string(buf);
}

class BrShader {
public:
    GLuint ID = 0;

    bool load(const std::string& vf, const std::string& ff) {
        std::vector<std::string> triedV, triedF;
        std::string vp = locate(vf, triedV), fp = locate(ff, triedF);
        if (vp.empty() || fp.empty()) {
            std::string m = "找不到着色器文件：" + vf + " / " + ff
                + "\n\n当前工作目录: " + brCwd() + "\nEXE 目录: " + brExeDir() + "\n\n已尝试路径:\n";
            for (const auto& p : triedV) m += "  " + p + "\n";
            m += "\n请检查：\n"
                "1) shaders/ 放在 .vcxproj 同级 或 exe 同级\n"
                "2) 真实文件名不是 backroom.vert.txt（资源管理器勾掉『隐藏已知文件类型的扩展名』）\n"
                "3) 4 个文件都在 shaders/ 里";
            brFatal(m);
            return false;
        }
        std::string vs = read(vp), fs = read(fp);
        if (vs.empty() || fs.empty()) { brFatal("着色器文件为空: " + vp + " / " + fp); return false; }
        const char* v = vs.c_str(); const char* f = fs.c_str();

        GLuint sv = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(sv, 1, &v, nullptr); glCompileShader(sv);
        std::string log;
        if (!check(sv, "VERTEX", log)) { brFatal("顶点着色器编译失败:\n" + vp + "\n\n" + log); return false; }
        GLuint sf = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(sf, 1, &f, nullptr); glCompileShader(sf);
        if (!check(sf, "FRAGMENT", log)) { brFatal("片元着色器编译失败:\n" + fp + "\n\n" + log); return false; }

        ID = glCreateProgram();
        glAttachShader(ID, sv); glAttachShader(ID, sf); glLinkProgram(ID);
        if (!check(ID, "PROGRAM", log)) { brFatal("着色器链接失败:\n\n" + log); return false; }
        glDeleteShader(sv); glDeleteShader(sf);
        return true;
    }

    void use() const { glUseProgram(ID); }
    GLint loc(const char* n) const { return glGetUniformLocation(ID, n); }
    void setMat4(const char* n, const glm::mat4& m) const { glUniformMatrix4fv(loc(n), 1, GL_FALSE, glm::value_ptr(m)); }
    void setVec3(const char* n, const glm::vec3& v) const { glUniform3fv(loc(n), 1, glm::value_ptr(v)); }
    void setFloat(const char* n, float v) const { glUniform1f(loc(n), v); }
    void setInt(const char* n, int   v) const { glUniform1i(loc(n), v); }

private:
    static std::string locate(const std::string& name, std::vector<std::string>& tried) {
        const char* dirs[] = { "", "shaders/", "./shaders/", "../shaders/",
                               "../../shaders/", "res/shaders/", "../" };
        for (auto d : dirs) tried.push_back(std::string(d) + name);
        std::string e = brExeDir();
        if (!e.empty()) {
            tried.push_back(e + name);
            tried.push_back(e + "shaders/" + name);
            tried.push_back(e + "../shaders/" + name);
            tried.push_back(e + "../../shaders/" + name);
            tried.push_back(e + "../../../shaders/" + name);
        }
        for (const auto& p : tried) {
            std::ifstream in(p, std::ios::binary);
            if (in.good()) return p;
        }
        return "";
    }
    static std::string read(const std::string& p) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return "";
        std::stringstream ss; ss << in.rdbuf();
        std::string s = ss.str();
        // 去 UTF-8 BOM
        if (s.size() >= 3 && (unsigned char)s[0] == 0xEF &&
            (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s.erase(0, 3);
        // 强制 #version 成为第一行（防 BOM / 缩进 / 前置空行 / 复制时带上的注释）
        size_t k = s.find("#version");
        if (k != std::string::npos && k > 0) s.erase(0, k);
        return s;
    }
    static bool check(GLuint id, const char* type, std::string& out) {
        GLint ok = 0; out.clear();
        if (std::string(type) == "PROGRAM") {
            glGetProgramiv(id, GL_LINK_STATUS, &ok);
            if (!ok) { GLchar log[4096] = { 0 }; glGetProgramInfoLog(id, 4096, nullptr, log); out = log; }
        }
        else {
            glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
            if (!ok) { GLchar log[4096] = { 0 }; glGetShaderInfoLog(id, 4096, nullptr, log); out = log; }
        }
        if (!ok) std::cerr << "[Backrooms] " << type << ": " << out << std::endl;
        return ok != 0;
    }
};

class BrCamera {
public:
    glm::vec3 Position, Front, Up, Right, WorldUp;
    float Yaw, Pitch, Speed, Sensitivity;
    BrCamera(glm::vec3 pos, float yawDeg = 90.0f, float pitchDeg = 0.0f)
        : Position(pos), WorldUp(0, 1, 0), Yaw(yawDeg), Pitch(pitchDeg),
        Speed(3.2f), Sensitivity(0.09f) {
        update();
    }
    glm::mat4 view() const { return glm::lookAt(Position, Position + Front, Up); }
    glm::vec3 move(int f, int b, int l, int r, float dt) {
        glm::vec3 fwd = glm::normalize(glm::vec3(Front.x, 0.0f, Front.z));
        glm::vec3 rgt = glm::normalize(glm::cross(fwd, WorldUp));
        glm::vec3 v(0.0f);
        if (f) v += fwd;  if (b) v -= fwd;
        if (l) v -= rgt;  if (r) v += rgt;
        if (glm::length(v) > 0.001f) v = glm::normalize(v) * Speed * dt;
        return v;
    }
    void look(float dx, float dy) {
        Yaw += dx * Sensitivity; Pitch += dy * Sensitivity;
        if (Pitch > 88.0f) Pitch = 88.0f;
        if (Pitch < -88.0f) Pitch = -88.0f;
        update();
    }
private:
    void update() {
        float y = glm::radians(Yaw), p = glm::radians(Pitch);
        Front = glm::normalize(glm::vec3(cosf(y) * cosf(p), sinf(p), sinf(y) * cosf(p)));
        Right = glm::normalize(glm::cross(Front, WorldUp));
        Up = glm::normalize(glm::cross(Right, Front));
    }
};
