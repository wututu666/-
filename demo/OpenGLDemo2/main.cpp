#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "BackroomUtils.h"          // 必须先于 GLFW（内含 glad.h）
#include <GLFW/glfw3.h>
#include <windows.h>
#pragma comment(lib, "user32.lib")
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

static const float CELL = 4.0f;
static const float WALL_H = 3.0f;
static const float EYE_H = 1.62f;
static const float PLAYER_R = 0.28f;
static const float STEP_H = 1.15f;
static const int   SPINE_LEN = 15;
static const int   MAX_LIGHTS = 8;

struct Vertex { glm::vec3 p, n; glm::vec2 uv; float m; };   // m: 0墙 1地毯 2天花板 3灯
struct World {
    std::set<std::pair<int, int>> cells;
    std::vector<glm::vec3> lampPos, lampBase;
    std::vector<Vertex>   verts;
    float minX = 0, maxX = 0, minZ = 0, maxZ = 0;
    unsigned seed = 0;
};

// ---------------- 启动诊断：弹窗 + 全路径搜索 + 自动清理 shader 源码 ----------------
static void fatalMsg(const std::string& m) {
    std::cerr << "[Backrooms] " << m << std::endl;
    MessageBoxA(nullptr, m.c_str(), "Backrooms 启动失败",
        MB_OK | MB_ICONERROR | MB_TOPMOST);
}
static std::string exeDir() {
    char b[MAX_PATH] = { 0 }; GetModuleFileNameA(nullptr, b, MAX_PATH);
    std::string p(b); size_t k = p.find_last_of("\\/");
    return (k == std::string::npos) ? std::string("") : p.substr(0, k + 1);
}
static std::string cwd() {
    char b[MAX_PATH] = { 0 }; GetCurrentDirectoryA(MAX_PATH, b);
    return std::string(b);
}
static std::vector<std::string> shaderDirs() {
    std::vector<std::string> d;
    const char* rel[] = { "", "shaders/", "./shaders/", "../shaders/",
                          "../../shaders/", "res/shaders/", "../" };
    for (auto r : rel) d.push_back(std::string(r));
    std::string e = exeDir();
    if (!e.empty()) {
        d.push_back(e);                    d.push_back(e + "shaders/");
        d.push_back(e + "../shaders/");   d.push_back(e + "../../shaders/");
        d.push_back(e + "../../../shaders/");
    }
    return d;
}
static std::string findShader(const std::string& name) {
    for (const auto& d : shaderDirs()) {
        std::string p = d + name;
        std::ifstream in(p, std::ios::binary);
        if (in.good()) return p;
    }
    return "";
}
static std::string readClean(const std::string& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return "";
    std::stringstream ss; ss << in.rdbuf();
    std::string s = ss.str();
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF &&
        (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s.erase(0, 3);
    size_t k = s.find("#version");                 // #version 必须是第一行
    if (k != std::string::npos && k > 0) s.erase(0, k);
    return s;
}
static bool shaderOK(GLuint id, bool isProgram, const std::string& tag,
    const std::string& file) {
    GLint ok = 0;
    if (isProgram) glGetProgramiv(id, GL_LINK_STATUS, &ok);
    else           glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (ok) return true;
    char log[4096] = { 0 };
    if (isProgram) glGetProgramInfoLog(id, 4096, nullptr, log);
    else           glGetShaderInfoLog(id, 4096, nullptr, log);
    std::string m = tag + " 失败";
    if (!file.empty()) m += "\n文件: " + file;
    m += "\n\n" + std::string(log);
    m += "\n\n提示: GLAD 需 gl >= 3.3 / profile = core；shader 用 UTF-8 无签名保存。";
    fatalMsg(m);
    return false;
}
static GLuint makeProgram(const std::string& vp, const std::string& fp,
    const char* tag) {
    std::string vs = readClean(vp), fs = readClean(fp);
    if (vs.empty() || fs.empty()) {
        fatalMsg(std::string(tag) + ": 着色器为空或无法读取\n" + vp + "\n" + fp);
        return 0;
    }
    const char* v = vs.c_str(); const char* f = fs.c_str();
    GLuint sv = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(sv, 1, &v, nullptr); glCompileShader(sv);
    if (!shaderOK(sv, false, std::string(tag) + " 顶点着色器", vp)) return 0;
    GLuint sf = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(sf, 1, &f, nullptr); glCompileShader(sf);
    if (!shaderOK(sf, false, std::string(tag) + " 片元着色器", fp)) return 0;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, sv); glAttachShader(prog, sf); glLinkProgram(prog);
    if (!shaderOK(prog, true, std::string(tag) + " 链接", "")) return 0;
    glDeleteShader(sv); glDeleteShader(sf);
    return prog;
}

// ---------------- 高度场：折点对齐格子边界，保证地板与高度场完全一致 ----------------
static float heightProfile(float z) {
    const float a = 3.5f * CELL, b = 5.5f * CELL, c = 7.5f * CELL, d = 9.5f * CELL;
    if (z <= a) return 0.0f;                          // 平地
    if (z < b) return STEP_H * (z - a) / (b - a);    // 上坡
    if (z <= c) return STEP_H;                        // 高台平地
    if (z < d) return STEP_H * (d - z) / (d - c);    // 下坡
    return 0.0f;                                      // 平地
}
static float groundAt(int gx, float z) { return (gx == 0) ? heightProfile(z) : 0.0f; }
static bool  has(const World& w, int gx, int gz) {
    return w.cells.count(std::make_pair(gx, gz)) != 0;
}

// ---------------- 随机布局：含坡主走廊 + 多段转角走廊 + 分支 ----------------
static void generateLayout(World& w, unsigned seed) {
    w.cells.clear();
    std::mt19937 rng(seed);
    const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    auto forbidden = [](int gx, int gz) { return (std::abs(gx) == 1 && gz <= 12); };
    auto add = [&](int gx, int gz) -> bool {
        if (forbidden(gx, gz) || has(w, gx, gz)) return false;
        w.cells.insert({ gx, gz }); return true;
        };
    for (int i = 0; i < SPINE_LEN; ++i) w.cells.insert({ 0, i });
    int cx = 0, cz = SPINE_LEN - 1;
    for (int i = 0; i < 2; ++i) { ++cz; w.cells.insert({ 0, cz }); }
    for (int k = 1; k <= 4; ++k) w.cells.insert({ k, 16 });          // 固定分支
    for (int k = 1; k <= 3; ++k) w.cells.insert({ 4, 16 + k });      // 分支自带转角
    int lastDir = 2, segs = 5 + (int)(rng() % 3);
    for (int s = 0; s < segs; ++s) {
        int chosen = -1;
        for (int t = 0; t < 16; ++t) {
            int d = (int)(rng() % 4);
            if (d == lastDir || d == (lastDir ^ 1)) continue;
            int nx = cx + dirs[d][0], nz = cz + dirs[d][1];
            if (forbidden(nx, nz) || has(w, nx, nz)) continue;
            chosen = d; break;
        }
        if (chosen < 0) for (int d = 0; d < 4; ++d) {
            int nx = cx + dirs[d][0], nz = cz + dirs[d][1];
            if (!forbidden(nx, nz) && !has(w, nx, nz)) { chosen = d; break; }
        }
        if (chosen < 0) break;
        int len = 2 + (int)(rng() % 3);
        for (int k = 0; k < len; ++k) {
            int nx = cx + dirs[chosen][0], nz = cz + dirs[chosen][1];
            if (!add(nx, nz)) break;
            cx = nx; cz = nz;
        }
        lastDir = chosen;
    }
    std::vector<std::pair<int, int>> cand(w.cells.begin(), w.cells.end());
    std::shuffle(cand.begin(), cand.end(), rng);
    int extra = 1 + (int)(rng() % 2);
    for (const auto& c : cand) {
        if (extra <= 0) break;
        if (c.first == 0 && c.second <= 12) continue;
        int d = (int)(rng() % 4), bx = c.first, bz = c.second;
        int len = 2 + (int)(rng() % 3);
        std::vector<std::pair<int, int>> tmp;
        bool ok = true;
        for (int k = 0; k < len; ++k) {
            bx += dirs[d][0]; bz += dirs[d][1];
            if (forbidden(bx, bz) || has(w, bx, bz)) { ok = false; break; }
            tmp.push_back({ bx, bz });
        }
        if (ok) { for (const auto& p : tmp) w.cells.insert(p); --extra; }
    }
}

static void buildLamps(World& w) {
    w.lampPos.clear(); w.lampBase.clear();
    std::vector<std::pair<int, int>> s(w.cells.begin(), w.cells.end());
    std::sort(s.begin(), s.end(), [](const std::pair<int, int>& a,
        const std::pair<int, int>& b) {
            return a.second != b.second ? a.second < b.second : a.first < b.first;
        });
    int n = std::min(MAX_LIGHTS, (int)s.size());
    for (int i = 0; i < n; ++i) {
        auto c = s[(size_t)((i + 0.5) * s.size() / n)];
        float x = c.first * CELL, z = c.second * CELL;
        float y = groundAt(c.first, z) + WALL_H;
        w.lampPos.push_back(glm::vec3(x, y - 0.05f, z));
        glm::vec3 col(1.0f, 0.93f, 0.74f);
        if (i == 2) col = glm::vec3(0.70f, 0.84f, 1.00f);   // 低恐：偏冷的灯
        if (i == 5) col = glm::vec3(0.32f, 0.31f, 0.26f);   // 低恐：将熄的暗灯
        w.lampBase.push_back(col);
    }
}

// ---------------- 全部几何由代码生成，仅在外边界生成墙 ----------------
static void quad(std::vector<Vertex>& o,
    glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
    glm::vec3 n, float m,
    glm::vec2 ua, glm::vec2 ub, glm::vec2 uc, glm::vec2 ud) {
    o.push_back({ a,n,ua,m }); o.push_back({ b,n,ub,m }); o.push_back({ c,n,uc,m });
    o.push_back({ a,n,ua,m }); o.push_back({ c,n,uc,m }); o.push_back({ d,n,ud,m });
}
static void buildGeometry(World& w) {
    w.verts.clear();
    w.minX = w.minZ = 1e9f; w.maxX = w.maxZ = -1e9f;
    for (const auto& c : w.cells) {
        float x = c.first * CELL, z = c.second * CELL;
        w.minX = std::min(w.minX, x - CELL / 2); w.maxX = std::max(w.maxX, x + CELL / 2);
        w.minZ = std::min(w.minZ, z - CELL / 2); w.maxZ = std::max(w.maxZ, z + CELL / 2);
    }
    for (const auto& c : w.cells) {
        int   gx = c.first, gz = c.second;
        float x0 = gx * CELL - CELL / 2, x1 = gx * CELL + CELL / 2;
        float z0 = gz * CELL - CELL / 2, z1 = gz * CELL + CELL / 2;
        float y0 = groundAt(gx, z0), y1 = groundAt(gx, z1);
        glm::vec2 u00(x0, z0), u10(x1, z0), u11(x1, z1), u01(x0, z1);
        quad(w.verts, glm::vec3(x0, y0, z0), glm::vec3(x1, y0, z0),
            glm::vec3(x1, y1, z1), glm::vec3(x0, y1, z1),
            glm::vec3(0, 1, 0), 1.0f, u00, u10, u11, u01);
        quad(w.verts, glm::vec3(x0, y0 + WALL_H, z0), glm::vec3(x1, y0 + WALL_H, z0),
            glm::vec3(x1, y1 + WALL_H, z1), glm::vec3(x0, y1 + WALL_H, z1),
            glm::vec3(0, -1, 0), 2.0f, u00, u10, u11, u01);
        if (!has(w, gx + 1, gz)) quad(w.verts,
            glm::vec3(x1, y0, z0), glm::vec3(x1, y1, z1),
            glm::vec3(x1, y1 + WALL_H, z1), glm::vec3(x1, y0 + WALL_H, z0),
            glm::vec3(-1, 0, 0), 0.0f, glm::vec2(z0, y0), glm::vec2(z1, y1),
            glm::vec2(z1, y1 + WALL_H), glm::vec2(z0, y0 + WALL_H));
        if (!has(w, gx - 1, gz)) quad(w.verts,
            glm::vec3(x0, y1, z1), glm::vec3(x0, y0, z0),
            glm::vec3(x0, y0 + WALL_H, z0), glm::vec3(x0, y1 + WALL_H, z1),
            glm::vec3(1, 0, 0), 0.0f, glm::vec2(z1, y1), glm::vec2(z0, y0),
            glm::vec2(z0, y0 + WALL_H), glm::vec2(z1, y1 + WALL_H));
        if (!has(w, gx, gz + 1)) quad(w.verts,
            glm::vec3(x1, y1, z1), glm::vec3(x0, y1, z1),
            glm::vec3(x0, y1 + WALL_H, z1), glm::vec3(x1, y1 + WALL_H, z1),
            glm::vec3(0, 0, -1), 0.0f, glm::vec2(x1, y1), glm::vec2(x0, y1),
            glm::vec2(x0, y1 + WALL_H), glm::vec2(x1, y1 + WALL_H));
        if (!has(w, gx, gz - 1)) quad(w.verts,
            glm::vec3(x0, y0, z0), glm::vec3(x1, y0, z0),
            glm::vec3(x1, y0 + WALL_H, z0), glm::vec3(x0, y0 + WALL_H, z0),
            glm::vec3(0, 0, 1), 0.0f, glm::vec2(x0, y0), glm::vec2(x1, y0),
            glm::vec2(x1, y0 + WALL_H), glm::vec2(x0, y0 + WALL_H));
    }
    for (const auto& p : w.lampPos) {
        float a = 0.85f, b = 0.22f;
        quad(w.verts, glm::vec3(p.x - a, p.y, p.z - b), glm::vec3(p.x + a, p.y, p.z - b),
            glm::vec3(p.x + a, p.y, p.z + b), glm::vec3(p.x - a, p.y, p.z + b),
            glm::vec3(0, -1, 0), 3.0f, glm::vec2(0, 0), glm::vec2(1, 0),
            glm::vec2(1, 1), glm::vec2(0, 1));
    }
}

// ---------------- 碰撞：玩家圆须整体落在格子并集内 ----------------
static bool walkable(const World& w, float x, float z) {
    int gx = (int)std::lround(x / CELL), gz = (int)std::lround(z / CELL);
    for (int dz = -1; dz <= 1; ++dz) for (int dx = -1; dx <= 1; ++dx) {
        if (!has(w, gx + dx, gz + dz)) continue;
        float cx = (gx + dx) * CELL, cz = (gz + dz) * CELL;
        if (std::fabs(x - cx) <= CELL * 0.5f + 1e-4f &&
            std::fabs(z - cz) <= CELL * 0.5f + 1e-4f) return true;
    }
    return false;
}
static bool canStand(const World& w, float x, float z) {
    if (!walkable(w, x, z)) return false;
    for (int i = 0; i < 8; ++i) {
        float a = (float)(i * 3.14159265358979 / 4.0);
        if (!walkable(w, x + PLAYER_R * std::cos(a), z + PLAYER_R * std::sin(a))) return false;
    }
    return true;
}

// ---------------- 右上角俯视小地图 ----------------
static void drawMinimap(const BrShader& sh, GLuint vao, GLuint vbo, int W, int H,
    const World& w, const BrCamera& cam) {
    const float S = 210.0f, PAD = 14.0f, M = 16.0f;
    float ox = (float)W - S - M, oy = M;
    float spanX = std::max(w.maxX - w.minX, 1.0f), spanZ = std::max(w.maxZ - w.minZ, 1.0f);
    float s = (S - 2 * PAD) / std::max(spanX, spanZ);
    float offx = (S - spanX * s) * 0.5f, offz = (S - spanZ * s) * 0.5f;
    auto mx = [&](float x) { return ox + offx + (x - w.minX) * s; };
    auto my = [&](float z) { return oy + offz + (z - w.minZ) * s; };
    std::vector<float> v; v.reserve(2400);
    auto vtx = [&](float x, float y, glm::vec4 c) {
        v.push_back(x); v.push_back(y);
        v.push_back(c.r); v.push_back(c.g); v.push_back(c.b); v.push_back(c.a);
        };
    auto rect = [&](float x0, float y0, float x1, float y1, glm::vec4 c) {
        vtx(x0, y0, c); vtx(x1, y0, c); vtx(x1, y1, c);
        vtx(x0, y0, c); vtx(x1, y1, c); vtx(x0, y1, c);
        };
    rect(ox, oy, ox + S, oy + S, glm::vec4(0.04f, 0.05f, 0.04f, 0.80f));
    glm::vec4 edge(0.48f, 0.52f, 0.34f, 0.95f);
    rect(ox, oy, ox + S, oy + 2, edge);     rect(ox, oy + S - 2, ox + S, oy + S, edge);
    rect(ox, oy, ox + 2, oy + S, edge);     rect(ox + S - 2, oy, ox + S, oy + S, edge);
    for (const auto& c : w.cells) {
        float a = mx(c.first * CELL - CELL * 0.5f) + 1.0f, b = my(c.second * CELL - CELL * 0.5f) + 1.0f;
        float d = mx(c.first * CELL + CELL * 0.5f) - 1.0f, e = my(c.second * CELL + CELL * 0.5f) - 1.0f;
        glm::vec4 col = (c.first == 0 && c.second <= 9)
            ? glm::vec4(0.55f, 0.48f, 0.24f, 0.92f) : glm::vec4(0.34f, 0.40f, 0.28f, 0.92f);
        rect(a, b, d, e, col);
    }
    for (const auto& p : w.lampPos)
        rect(mx(p.x) - 2, my(p.z) - 2, mx(p.x) + 2, my(p.z) + 2,
            glm::vec4(1.0f, 0.90f, 0.50f, 1.0f));
    float px = mx(cam.Position.x), py = my(cam.Position.z);
    glm::vec2 f(cam.Front.x, cam.Front.z);
    if (glm::length(f) > 0.001f) f = glm::normalize(f);
    glm::vec2 q(-f.y, f.x);
    const float L = 17.0f, hw = 1.8f;
    glm::vec4 dc(1.0f, 0.75f, 0.35f, 0.95f);
    vtx(px + q.x * hw, py + q.y * hw, dc); vtx(px - q.x * hw, py - q.y * hw, dc);
    vtx(px + f.x * L - q.x * hw, py + f.y * L - q.y * hw, dc);
    vtx(px + q.x * hw, py + q.y * hw, dc); vtx(px + f.x * L - q.x * hw, py + f.y * L - q.y * hw, dc);
    vtx(px + f.x * L + q.x * hw, py + f.y * L + q.y * hw, dc);
    rect(px - 3.2f, py - 3.2f, px + 3.2f, py + 3.2f, glm::vec4(1.0f, 0.32f, 0.24f, 1.0f));
    sh.use();
    sh.setMat4("uOrtho", glm::ortho(0.0f, (float)W, (float)H, 0.0f, -1.0f, 1.0f));
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_DYNAMIC_DRAW);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(v.size() / 6));
    glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST);
    glBindVertexArray(0);
}

static BrCamera* gCam = nullptr;
static bool   gFirst = true, gLocked = true;
static double gLX = 0, gLY = 0;
static int    gW = 1280, gH = 720;
static void mouse_cb(GLFWwindow*, double x, double y) {
    if (!gLocked || !gCam) return;
    if (gFirst) { gLX = x; gLY = y; gFirst = false; return; }
    gCam->look((float)(x - gLX), (float)(gLY - y));
    gLX = x; gLY = y;
}
static void fb_cb(GLFWwindow*, int w, int h) { gW = w; gH = h; glViewport(0, 0, w, h); }

int main(int argc, char** argv) {
    if (!glfwInit()) { fatalMsg("glfwInit 失败。"); return -1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(gW, gH, "Backrooms", nullptr, nullptr);
    if (!win) {
        fatalMsg("创建窗口/OpenGL 3.3 上下文失败。\n请确认 GLAD 生成时 gl >= 3.3、profile = core，且 glad.c 已加入项目。");
        glfwTerminate(); return -1;
    }
    glfwMakeContextCurrent(win);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        fatalMsg("GLAD 初始化失败。\n请确认 glad.c 已加入项目，且 GLAD 生成时勾选了 Generate a loader。");
        glfwTerminate(); return -1;
    }
    glViewport(0, 0, gW, gH);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glfwSwapInterval(1);
    glfwSetCursorPosCallback(win, mouse_cb);
    glfwSetFramebufferSizeCallback(win, fb_cb);
    glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    // 先定位 4 个独立 .vert/.frag 文件，再运行时读盘编译
    std::string vp = findShader("backroom.vert"), fp = findShader("backroom.frag");
    std::string mvp = findShader("minimap.vert"), mfp = findShader("minimap.frag");
    if (vp.empty() || fp.empty() || mvp.empty() || mfp.empty()) {
        std::string m = "找不到着色器文件。\n\n工作目录: " + cwd()
            + "\nEXE 目录: " + exeDir() + "\n\n找到情况:\n"
            + "  backroom.vert : " + (vp.empty() ? "未找到" : vp) + "\n"
            + "  backroom.frag : " + (fp.empty() ? "未找到" : fp) + "\n"
            + "  minimap.vert  : " + (mvp.empty() ? "未找到" : mvp) + "\n"
            + "  minimap.frag  : " + (mfp.empty() ? "未找到" : mfp) + "\n\n已尝试目录:\n";
        for (const auto& d : shaderDirs()) m += "  " + (d.empty() ? std::string("(当前目录)") : d) + "\n";
        m += "\n常见原因:\n1) shaders/ 不在 .vcxproj 同级、也不在 exe 同级\n"
            "2) 实际文件名是 backroom.vert.txt（资源管理器隐藏了扩展名）\n"
            "3) 4 个文件没有全部复制进 shaders/";
        fatalMsg(m);
        glfwTerminate(); return -1;
    }
    BrShader scene, mm;
    scene.ID = makeProgram(vp, fp, "场景");      // 从磁盘读取并编译，失败会弹日志
    mm.ID = makeProgram(mvp, mfp, "小地图");
    if (!scene.ID || !mm.ID) { glfwTerminate(); return -1; }

    GLuint sceneVAO = 0, sceneVBO = 0, mmVAO = 0, mmVBO = 0;
    glGenVertexArrays(1, &sceneVAO); glGenBuffers(1, &sceneVBO);
    glBindVertexArray(sceneVAO); glBindBuffer(GL_ARRAY_BUFFER, sceneVBO);
    const GLsizei ST = 9 * sizeof(float);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, ST, (void*)0);                   glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, ST, (void*)(3 * sizeof(float)));   glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, ST, (void*)(6 * sizeof(float)));   glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, ST, (void*)(8 * sizeof(float)));   glEnableVertexAttribArray(3);
    glGenVertexArrays(1, &mmVAO); glGenBuffers(1, &mmVBO);
    glBindVertexArray(mmVAO); glBindBuffer(GL_ARRAY_BUFFER, mmVBO);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);                    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(2 * sizeof(float)));  glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    World world;
    auto rebuild = [&](unsigned sd) {
        world.seed = sd;
        generateLayout(world, sd);
        buildLamps(world);
        buildGeometry(world);
        glBindBuffer(GL_ARRAY_BUFFER, sceneVBO);
        glBufferData(GL_ARRAY_BUFFER, world.verts.size() * sizeof(Vertex),
            world.verts.data(), GL_DYNAMIC_DRAW);
        };
    unsigned seed = (argc > 1) ? (unsigned)std::strtoul(argv[1], nullptr, 10)
        : (unsigned)std::time(nullptr) ^ (unsigned)std::random_device{}();
    rebuild(seed);

    BrCamera cam(glm::vec3(0.0f, EYE_H, 0.0f), 90.0f, 0.0f);   // 面朝 +Z
    gCam = &cam;
    const glm::vec3 fogColor(0.15f, 0.16f, 0.12f);
    double last = glfwGetTime(), tTitle = last;
    int frames = 0;
    bool rHeld = false, fHeld = false;

    while (!glfwWindowShouldClose(win)) {
        double now = glfwGetTime();
        float dt = (float)std::min(now - last, 0.05);
        last = now;
        float t = (float)now;
        if (glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS) break;

        bool rDown = glfwGetKey(win, GLFW_KEY_R) == GLFW_PRESS;
        if (rDown && !rHeld) {
            rebuild((unsigned)std::time(nullptr) ^ (unsigned)(now * 1000.0));
            cam.Position = glm::vec3(0.0f, EYE_H, 0.0f);
            cam.Yaw = 90.0f; cam.Pitch = 0.0f; cam.look(0, 0);
        }
        rHeld = rDown;
        bool fDown = glfwGetKey(win, GLFW_KEY_F) == GLFW_PRESS;
        if (fDown && !fHeld) {
            gLocked = !gLocked;
            glfwSetInputMode(win, GLFW_CURSOR,
                gLocked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
            gFirst = true;
        }
        fHeld = fDown;

        cam.Speed = 3.2f * ((glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) ? 1.8f : 1.0f);
        glm::vec3 v = cam.move(
            glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS,
            glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS,
            glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS,
            glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS, dt);
        bool moving = glm::length(v) > 0.0001f;
        float nx = cam.Position.x + v.x;
        if (canStand(world, nx, cam.Position.z)) cam.Position.x = nx;
        float nz = cam.Position.z + v.z;
        if (canStand(world, cam.Position.x, nz)) cam.Position.z = nz;
        int gx = (int)std::lround(cam.Position.x / CELL);
        float bob = 0.014f * std::sin(t * 1.15f)
            + (moving ? 0.020f * std::sin(t * 7.4f) : 0.0f);
        cam.Position.y = groundAt(gx, cam.Position.z) + EYE_H + bob;

        glClearColor(fogColor.r, fogColor.g, fogColor.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glm::mat4 proj = glm::perspective(glm::radians(72.0f),
            (float)gW / (float)std::max(gH, 1), 0.05f, 260.0f);
        scene.use();
        scene.setMat4("uProj", proj);
        scene.setMat4("uView", cam.view());
        scene.setVec3("uCamPos", cam.Position);
        scene.setVec3("uFogColor", fogColor);
        scene.setFloat("uFogDensity", 0.028f);
        scene.setFloat("uTime", t);
        int n = (int)world.lampPos.size();
        glm::vec3 lp[MAX_LIGHTS], lc[MAX_LIGHTS];
        for (int i = 0; i < n; ++i) {
            lp[i] = world.lampPos[i];
            float fl = 0.95f + 0.045f * std::sin(t * 0.63f + i * 2.1f)
                + 0.012f * std::sin(t * 1.7f + i * 0.7f);
            if (i == 5) fl *= 0.55f + 0.10f * std::sin(t * 0.30f);
            lc[i] = world.lampBase[i] * (1.30f * fl);
        }
        glUniform3fv(scene.loc("uLightPos[0]"), n, glm::value_ptr(lp[0]));
        glUniform3fv(scene.loc("uLightColor[0]"), n, glm::value_ptr(lc[0]));
        scene.setInt("uNumLights", n);
        glBindVertexArray(sceneVAO);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)world.verts.size());
        drawMinimap(mm, mmVAO, mmVBO, gW, gH, world, cam);

        ++frames;
        if (now - tTitle >= 0.5) {
            char title[256];
            std::snprintf(title, sizeof(title),
                "Backrooms | FPS: %.0f | Pos: (%.2f, %.2f, %.2f) | Seed: %u | WASD / F / R",
                frames / (now - tTitle), cam.Position.x, cam.Position.y,
                cam.Position.z, world.seed);
            glfwSetWindowTitle(win, title);
            frames = 0; tTitle = now;
        }
        glfwSwapBuffers(win);
        glfwPollEvents();
    }
    glfwTerminate();
    return 0;
}
