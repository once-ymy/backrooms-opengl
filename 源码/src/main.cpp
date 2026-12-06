// main.cpp —— 第一人称"后室"场景（随机布局 / 程序化材质 / 点光源 / 指数雾 / 小地图）
// 依赖：OpenGL 3.3 Core + GLAD + GLFW + GLM；着色器全部为磁盘上的 .vert/.frag 文件
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

#include "Shader.h"
#include "Camera.h"
#include "scene.h"

// ------------------------------------------------------------------ 基础工具
static std::string gExeDir = ".";

static std::string resolvePath(const std::string& rel)
{
    const std::string cands[] = { rel, "../" + rel, gExeDir + "/" + rel };
    for (const auto& c : cands) {
        std::ifstream f(c);
        if (f.good()) return c;
    }
    return rel;
}

static inline float fractf(float x) { return x - std::floor(x); }

static inline float hash11(float p)
{
    p = fractf(p * 0.1031f);
    p *= p + 33.33f;
    p *= p + p;
    return fractf(p);
}

// 与 scene.frag 中 flicker() 完全一致，保证灯面板亮度与光照强度同步变化
static inline float flickerCxx(float ph, float t)
{
    float s = 0.90f + 0.06f * std::sin(t * 2.7f + ph * 6.2831f) + 0.04f * std::sin(t * 7.3f + ph * 3.1f);
    float g = hash11(std::floor(t * 4.0f) + ph * 13.0f);
    if (g > 0.94f) s *= 0.70f;
    return s;
}

// ------------------------------------------------------------------ 全局状态
static int gW = 1280, gH = 720;
static Camera gCam(glm::vec3(4.5f, br::EYE, 4.5f), glm::vec3(0, 1, 0), -90.0f, 0.0f);
static float gBobbing = 0.0f;

static void framebufferSizeCallback(GLFWwindow*, int w, int h)
{
    gW = std::max(1, w);
    gH = std::max(1, h);
    glViewport(0, 0, w, h);
}

static bool gFirstMouse = true;
static float gLastX = 0.0f, gLastY = 0.0f;

static void mouseCallback(GLFWwindow* window, double xpos, double ypos)
{
    if (gFirstMouse) { gLastX = (float)xpos; gLastY = (float)ypos; gFirstMouse = false; }
    float dx = (float)xpos - gLastX;
    float dy = gLastY - (float)ypos;
    gLastX = (float)xpos; gLastY = (float)ypos;
    gCam.ProcessMouseMovement(dx, dy);
}

// ------------------------------------------------------------------ 碰撞
static bool canStand(const br::Level& L, const glm::vec3& p)
{
    const float r = 0.36f;
    int cx = (int)std::floor(p.x / br::CELL);
    int cz = (int)std::floor(p.z / br::CELL);
    if (!L.isWalkable(cx, cz)) return false;
    const float base = L.elev[cz * br::MW + cx];
    const float off[4][2] = { {r, r}, {r, -r}, {-r, r}, {-r, -r} };
    for (const auto& o : off) {
        int x = (int)std::floor((p.x + o[0]) / br::CELL);
        int z = (int)std::floor((p.z + o[1]) / br::CELL);
        if (!L.isWalkable(x, z)) return false;
        if (std::fabs(L.elev[z * br::MW + x] - base) > 0.62f) return false;   // 台阶过高，禁止跨越
    }
    return true;
}

// ------------------------------------------------------------------ HUD（俯视小地图）
struct HudVert { glm::vec2 p; glm::vec3 c; };

static void pushRect(std::vector<HudVert>& v, float x, float y, float w, float h, glm::vec3 col)
{
    HudVert a{{x, y}, col}, b{{x + w, y}, col}, c{{x + w, y + h}, col}, d{{x, y + h}, col};
    v.push_back(a); v.push_back(b); v.push_back(c);
    v.push_back(a); v.push_back(c); v.push_back(d);
}

static void buildMinimap(std::vector<HudVert>& v, const br::Level& L)
{
    const float px = 6.0f;                       // 每格像素
    const float margin = 12.0f;
    const float mapW = br::MW * px, mapH = br::MH * px;
    const float ox = (float)gW - margin - mapW;  // 右上角
    const float oy = margin;

    pushRect(v, ox - 4, oy - 4, mapW + 8, mapH + 8, glm::vec3(0.03f, 0.035f, 0.03f));

    for (int z = 0; z < br::MH; ++z)
        for (int x = 0; x < br::MW; ++x) {
            if (!L.isOpen(x, z)) continue;
            float e = L.elev[z * br::MW + x];
            float t = std::min(1.0f, std::max(0.0f, (e + 2.0f) / 4.0f));
            glm::vec3 col = glm::mix(glm::vec3(0.20f, 0.22f, 0.19f), glm::vec3(0.62f, 0.62f, 0.55f), t);
            if (L.noGo[z * br::MW + x]) col = glm::vec3(0.30f, 0.06f, 0.06f);
            pushRect(v, ox + x * px, oy + z * px, px, px, col);
        }

    for (const auto& lp : L.lamps) {
        float mx = ox + (lp.pos.x / br::CELL) * px;
        float mz = oy + (lp.pos.z / br::CELL) * px;
        pushRect(v, mx - 1.5f, mz - 1.5f, 3.0f, 3.0f, glm::vec3(1.0f, 0.95f, 0.55f));
    }

    // 玩家
    float px0 = ox + (gCam.Position.x / br::CELL) * px;
    float pz0 = oy + (gCam.Position.z / br::CELL) * px;
    pushRect(v, px0 - 3.0f, pz0 - 3.0f, 6.0f, 6.0f, glm::vec3(1.0f, 0.25f, 0.15f));
    // 朝向短线
    glm::vec3 f = glm::normalize(glm::vec3(gCam.Front.x, 0.0f, gCam.Front.z));
    for (float s = 0.0f; s < 9.0f; s += 1.0f)
        pushRect(v, px0 + f.x * s - 1.0f, pz0 + f.z * s - 1.0f, 2.0f, 2.0f, glm::vec3(1.0f, 0.55f, 0.30f));
}

// ------------------------------------------------------------------ 渲染
static void renderScene(Shader& scene, Shader& hud, GLuint vao, GLsizei count,
                        GLuint hudVao, GLuint hudVbo, const br::Level& L, float time, bool drawHud)
{
    glm::mat4 proj = glm::perspective(glm::radians(70.0f), (float)gW / (float)gH, 0.05f, 120.0f);
    glm::mat4 view = gCam.GetViewMatrix();

    // 取距离相机最近的 8 盏灯作为点光源
    std::vector<int> order(L.lamps.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return glm::distance(L.lamps[a].pos, gCam.Position) < glm::distance(L.lamps[b].pos, gCam.Position);
    });
    int nLights = std::min<int>(8, (int)order.size());

    std::vector<glm::vec3> lpos, lcol;
    std::vector<float> lpow;
    for (int i = 0; i < nLights; ++i) {
        const br::Lamp& lp = L.lamps[order[i]];
        lpos.push_back(lp.pos);
        lcol.push_back(glm::vec3(1.00f, 0.97f, 0.86f));
        lpow.push_back(1.9f * flickerCxx(lp.phase, time));
    }

    scene.use();
    scene.setMat4("uProj", proj);
    scene.setMat4("uView", view);
    scene.setInt("uLightCount", nLights);
    if (nLights > 0) {
        glUniform3fv(glGetUniformLocation(scene.ID, "uLightPos"), nLights, glm::value_ptr(lpos[0]));
        glUniform3fv(glGetUniformLocation(scene.ID, "uLightColor"), nLights, glm::value_ptr(lcol[0]));
        glUniform1fv(glGetUniformLocation(scene.ID, "uLightPower"), nLights, lpow.data());
    }
    scene.setVec3("uCamPos", gCam.Position);
    scene.setFloat("uTime", time);
    scene.setFloat("uFogDensity", 0.052f);
    scene.setVec3("uFogColor", glm::vec3(0.028f, 0.030f, 0.030f));

    glClearColor(0.02f, 0.022f, 0.022f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, count);
    glBindVertexArray(0);

    if (drawHud) {
        std::vector<HudVert> hv;
        buildMinimap(hv, L);
        glDisable(GL_DEPTH_TEST);
        hud.use();
        glm::mat4 ortho = glm::ortho(0.0f, (float)gW, (float)gH, 0.0f, -1.0f, 1.0f);
        hud.setMat4("uOrtho", ortho);
        glBindVertexArray(hudVao);
        glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
        glBufferData(GL_ARRAY_BUFFER, hv.size() * sizeof(HudVert), hv.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)hv.size());
        glEnable(GL_DEPTH_TEST);
    }
}

// ------------------------------------------------------------------ 截屏（BMP）
static void writeBMP(const std::string& path, int w, int h, const std::vector<unsigned char>& rgb)
{
    const int rowSize = (w * 3 + 3) & ~3;
    const int dataSize = rowSize * h;
    unsigned char header[54];
    std::memset(header, 0, 54);
    header[0] = 'B'; header[1] = 'M';
    int fileSize = 54 + dataSize;
    std::memcpy(header + 2, &fileSize, 4);
    int off = 54; std::memcpy(header + 10, &off, 4);
    int dib = 40; std::memcpy(header + 14, &dib, 4);
    std::memcpy(header + 18, &w, 4);
    std::memcpy(header + 22, &h, 4);
    short planes = 1; std::memcpy(header + 26, &planes, 2);
    short bpp = 24;  std::memcpy(header + 28, &bpp, 2);
    std::memcpy(header + 34, &dataSize, 4);

    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(header, 1, 54, f);
    std::vector<unsigned char> row(rowSize, 0);
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = &rgb[(size_t)y * w * 3];
        for (int x = 0; x < w; ++x) {
            row[x * 3 + 0] = src[x * 3 + 2];
            row[x * 3 + 1] = src[x * 3 + 1];
            row[x * 3 + 2] = src[x * 3 + 0];
        }
        std::fwrite(row.data(), 1, rowSize, f);
    }
    std::fclose(f);
}

// ------------------------------------------------------------------ 截图取景
struct Shot { std::string name; glm::vec3 pos; float yaw; float pitch; };

static float yawTo(float dx, float dz) { return glm::degrees(std::atan2(dz, dx)); }

// 选择朝向：在四个方向中挑视野最长的可通行方向，避免镜头怼墙
static float faceOpen(const br::Level& L, int x, int z)
{
    const int dx[4] = {1, -1, 0, 0}, dz[4] = {0, 0, 1, -1};
    const float yaw[4] = {0.0f, 180.0f, 90.0f, -90.0f};
    int best = -1, bestLen = -1;
    for (int k = 0; k < 4; ++k) {
        int len = 0;
        while (L.isOpen(x + dx[k] * (len + 1), z + dz[k] * (len + 1))) ++len;
        if (len > bestLen) { bestLen = len; best = k; }
    }
    return bestLen > 0 ? yaw[best] : -90.0f;
}

static std::vector<Shot> buildShots(const br::Level& L)
{
    std::vector<Shot> shots;
    const float C = br::CELL;

    auto cellCenter = [&](int x, int z) {
        float fx = (x + 0.5f) * C, fz = (z + 0.5f) * C;
        return glm::vec3(fx, L.floorAt(fx, fz) + br::EYE, fz);
    };

    // 1) 起点：平地 + 近处灯
    shots.push_back({"01_start_flat", L.startPos + glm::vec3(0, br::EYE, 0), L.startYaw, -2.0f});

    // 2) 最长直廊：从一端看纵深
    int bl = 0, bx = 1, bz = 1, bdir = 0;
    for (int z = 1; z < br::MH - 1; ++z)
        for (int x = 1; x < br::MW - 1; ++x) {
            if (!L.isOpen(x, z)) continue;
            int l = 0;
            while (L.isOpen(x + l, z)) ++l;
            if (l > bl) { bl = l; bx = x; bz = z; bdir = 0; }
            l = 0;
            while (L.isOpen(x, z + l)) ++l;
            if (l > bl) { bl = l; bx = x; bz = z; bdir = 1; }
        }
    shots.push_back({"02_long_corridor", cellCenter(bx, bz),
                     bdir == 0 ? 0.0f : 90.0f, -1.0f});

    // 3) 坡道：站在坡顶俯视连续下坡
    {
        bool rampDone = false;
        for (int dir = 0; dir < 2 && !rampDone; ++dir) {
            const int ax = dir == 0 ? 1 : 0, az = dir == 0 ? 0 : 1;
            for (int z = 1; z < br::MH - 1 && !rampDone; ++z) {
                for (int x = 1; x < br::MW - 1 && !rampDone; ++x) {
                    if (!L.isOpen(x, z)) continue;
                    float h = L.elev[z * br::MW + x];
                    bool ok = true;
                    for (int k = 1; k <= 3; ++k) {
                        int nx = x + ax * k, nz = z + az * k;
                        if (!L.isOpen(nx, nz) || !(L.elev[nz * br::MW + nx] < h - 0.20f)) { ok = false; break; }
                        h = L.elev[nz * br::MW + nx];
                    }
                    if (!ok) continue;
                    shots.push_back({"03_ramp_down", cellCenter(x, z), dir == 0 ? 0.0f : 90.0f, -16.0f});
                    rampDone = true;
                }
            }
        }
        if (!rampDone) {   // 兜底：任取略有高差的位置
            for (int z = 1; z < br::MH - 1 && !rampDone; ++z)
                for (int x = 1; x < br::MW - 1; ++x) {
                    if (L.isOpen(x, z) && L.isOpen(x + 1, z) &&
                        std::fabs(L.elev[z * br::MW + x + 1] - L.elev[z * br::MW + x]) > 0.2f) {
                        shots.push_back({"03_ramp_down", cellCenter(x, z), 0.0f, -12.0f});
                        rampDone = true;
                        break;
                    }
                }
        }
    }
    // 4) 分支路口
    for (int z = 2; z < br::MH - 2; ++z) {
        for (int x = 2; x < br::MW - 2; ++x) {
            if (!L.isOpen(x, z)) continue;
            int n = L.isOpen(x - 1, z) + L.isOpen(x + 1, z) + L.isOpen(x, z - 1) + L.isOpen(x, z + 1);
            if (n >= 3) {
                float yaw = L.isOpen(x - 1, z) ? 180.0f : 0.0f;
                shots.push_back({"04_branch_junction", cellCenter(x, z), yaw, -2.0f});
                goto junctionDone;
            }
        }
    }
junctionDone:

    // 5) 无灯暗区
    {
        int bestX = 1, bestZ = 1; float bestD = -1.0f;
        for (int z = 1; z < br::MH - 1; ++z)
            for (int x = 1; x < br::MW - 1; ++x) {
                if (!L.isOpen(x, z)) continue;
                float dmin = 1e9f;
                for (const auto& lp : L.lamps)
                    dmin = std::min(dmin, glm::distance(lp.pos, cellCenter(x, z)));
                if (dmin > bestD) { bestD = dmin; bestX = x; bestZ = z; }
            }
        shots.push_back({"05_dark_area", cellCenter(bestX, bestZ), faceOpen(L, bestX, bestZ), -2.0f});
    }

    // 6) 灯下光池：沿走廊后退两格回望荧光灯
    {
        const int d2[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        bool placed = false;
        for (const auto& lp : L.lamps) {
            int lx = (int)(lp.pos.x / C), lz = (int)(lp.pos.z / C);
            for (int k = 0; k < 4 && !placed; ++k) {
                int ax = d2[k][0], az = d2[k][1];
                if (!L.isOpen(lx + ax, lz + az) || !L.isOpen(lx + ax * 2, lz + az * 2)) continue;
                glm::vec3 p = cellCenter(lx + ax * 2, lz + az * 2);
                shots.push_back({"06_under_lamp", p, yawTo(-ax, -az), 6.0f});
                placed = true;
            }
            if (placed) break;
        }
    }

    // 7) 开阔房间
    for (int z = 1; z < br::MH - 1; ++z) {
        for (int x = 1; x < br::MW - 1; ++x) {
            if (!L.isOpen(x, z)) continue;
            bool all = true;
            for (int dz = -1; dz <= 1 && all; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                    if (!L.isOpen(x + dx, z + dz)) { all = false; break; }
            if (all) {
                shots.push_back({"07_open_room", cellCenter(x, z), faceOpen(L, x, z), -3.0f});
                goto roomDone;
            }
        }
    }
roomDone:

    // 8) 死胡同尽头的剪影（低恐元素）
    if (L.hasSilhouette) {
        int sx = (int)(L.silhouette.x / C), sz = (int)(L.silhouette.z / C);
        for (int k = 1; k <= 4; ++k) {
            const int nb[4][2] = {{sx, sz + k}, {sx, sz - k}, {sx + k, sz}, {sx - k, sz}};
            bool placed = false;
            for (auto& b : nb) {
                if (!L.isOpen(b[0], b[1]) || L.noGo[b[1] * br::MW + b[0]]) continue;
                glm::vec3 p = cellCenter(b[0], b[1]);
                float dx = L.silhouette.x - p.x, dz = L.silhouette.z - p.z;
                shots.push_back({"08_far_silhouette", p, yawTo(dx, dz), -1.0f});
                placed = true;
                break;
            }
            if (placed) break;
        }
    }
    return shots;
}

// ------------------------------------------------------------------ main
int main(int argc, char** argv)
{
    bool shotMode = false;
    bool demoMode = false;
    float demoSeconds = 6.0f;
    std::string shotDir = "shots";
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--shots") {
            shotMode = true;
            if (i + 1 < argc) shotDir = argv[i + 1];
        } else if (std::string(argv[i]) == "--demo") {
            demoMode = true;
            if (i + 1 < argc) demoSeconds = (float)std::atof(argv[i + 1]);
        }
    }
    if (argc > 0) {
        std::string p = argv[0];
        size_t pos = p.find_last_of("\\/");
        if (pos != std::string::npos) gExeDir = p.substr(0, pos);
    }

    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    const char* title = "BACKROOMS | loading...";
    GLFWwindow* window = glfwCreateWindow(gW, gH, title, nullptr, nullptr);
    if (!window) {
        std::printf("Failed to create GLFW window\n");
        glfwTerminate();
        return -1;
    }
    glfwMakeContextCurrent(window);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::printf("Failed to initialize GLAD\n");
        return -1;
    }
    glViewport(0, 0, gW, gH);
    glfwSetFramebufferSizeCallback(window, framebufferSizeCallback);

    // 每次启动随机布局
    unsigned int seed = (unsigned int)(glfwGetTime() * 100000.0) ^ (unsigned int)std::rand();
    if (shotMode) seed = 20251206u;
    br::Level L;
    br::generate(L, seed);
    std::printf("layout seed = %u  vertices = %zu  lamps = %zu\n", seed, L.verts.size(), L.lamps.size());
    {
        float lo = 1e9f, hi = -1e9f; int steps = 0;
        for (int z = 0; z < br::MH; ++z)
            for (int x = 0; x < br::MW; ++x) {
                if (!L.isOpen(x, z)) continue;
                float e = L.elev[z * br::MW + x];
                lo = std::min(lo, e); hi = std::max(hi, e);
                if (L.isOpen(x + 1, z) && std::fabs(L.elev[z * br::MW + x + 1] - e) > 0.15f) ++steps;
                if (L.isOpen(x, z + 1) && std::fabs(L.elev[(z + 1) * br::MW + x] - e) > 0.15f) ++steps;
            }
        std::printf("elevation range [%.2f, %.2f]  slope steps = %d\n", lo, hi, steps);
    }

    glEnable(GL_MULTISAMPLE);

    // 场景 VAO
    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, L.verts.size() * sizeof(br::Vertex), L.verts.data(), GL_STATIC_DRAW);
    const GLsizei stride = sizeof(br::Vertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(br::Vertex, pos));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(br::Vertex, nrm));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(br::Vertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(br::Vertex, mat));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(br::Vertex, phase));
    glEnableVertexAttribArray(4);

    // HUD VAO
    GLuint hudVao = 0, hudVbo = 0;
    glGenVertexArrays(1, &hudVao);
    glGenBuffers(1, &hudVbo);
    glBindVertexArray(hudVao);
    glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 1024 * sizeof(HudVert), nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(HudVert), (void*)offsetof(HudVert, p));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(HudVert), (void*)offsetof(HudVert, c));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    Shader sceneShader(resolvePath("shaders/scene.vert").c_str(), resolvePath("shaders/scene.frag").c_str());
    Shader hudShader(resolvePath("shaders/hud.vert").c_str(), resolvePath("shaders/hud.frag").c_str());

    const GLsizei vertCount = (GLsizei)L.verts.size();

    // ---------------- 截图模式 ----------------
    if (shotMode) {
        std::vector<Shot> shots = buildShots(L);
        std::vector<unsigned char> buf((size_t)gW * gH * 3);
        for (size_t i = 0; i < shots.size(); ++i) {
            const Shot& s = shots[i];
            gCam.Position = s.pos;
            gCam.Yaw = s.yaw;
            gCam.Pitch = s.pitch;
            gCam.ProcessMouseMovement(0.0f, 0.0f);   // 触发相机向量更新

            glfwPollEvents();
            renderScene(sceneShader, hudShader, vao, vertCount, hudVao, hudVbo, L, 1.7f, true);
            glFinish();
            glReadPixels(0, 0, gW, gH, GL_RGB, GL_UNSIGNED_BYTE, buf.data());
            std::string path = shotDir + "/" + s.name + ".bmp";
            writeBMP(path, gW, gH, buf);
            std::printf("saved %s\n", path.c_str());
        }
        glfwDestroyWindow(window);
        glfwTerminate();
        return 0;
    }

    // ---------------- 交互模式 ----------------
    glfwSetCursorPosCallback(window, mouseCallback);
    if (!demoMode) glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gCam.Position = glm::vec3(L.startPos.x, L.floorAt(L.startPos.x, L.startPos.z) + br::EYE, L.startPos.z);
    gCam.Yaw = L.startYaw;
    gCam.Pitch = 0.0f;

    double last = glfwGetTime();
    double fpsTimer = last;
    int frames = 0;
    char titleBuf[256];
    double demoStart = glfwGetTime();
    int totalFrames = 0;

    while (!glfwWindowShouldClose(window)) {
        double now = glfwGetTime();
        float dt = (float)(now - last);
        last = now;

        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
            glfwSetWindowShouldClose(window, GLFW_TRUE);

        // —— 第一人称移动（WASD）+ 碰撞 ——
        glm::vec3 frontFlat = glm::normalize(glm::vec3(gCam.Front.x, 0.0f, gCam.Front.z));
        glm::vec3 rightFlat = glm::normalize(glm::cross(frontFlat, glm::vec3(0, 1, 0)));
        glm::vec3 move(0.0f);
        if (demoMode || glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) move += frontFlat;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) move -= frontFlat;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) move += rightFlat;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) move -= rightFlat;

        float speed = 2.1f;
        if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) speed = 3.6f;
        if (glm::length(move) > 0.0f) {
            move = glm::normalize(move) * speed * dt;
            glm::vec3 p = gCam.Position;
            glm::vec3 tryX(p.x + move.x, p.y, p.z);
            if (canStand(L, tryX)) p.x = tryX.x;
            glm::vec3 tryZ(p.x, p.y, p.z + move.z);
            if (canStand(L, tryZ)) p.z = tryZ.z;
            gCam.Position = p;
            gBobbing += speed * dt * 4.2f;
        }
        float bob = std::sin(gBobbing) * 0.018f;
        gCam.Position.y = L.floorAt(gCam.Position.x, gCam.Position.z) + br::EYE + bob;

        renderScene(sceneShader, hudShader, vao, vertCount, hudVao, hudVbo, L, (float)now, true);
        glfwSwapBuffers(window);
        glfwPollEvents();

        // —— 标题栏周期刷新 FPS 与坐标 ——
        ++frames;
        ++totalFrames;
        if (now - fpsTimer >= 0.25) {
            float fps = (float)frames / (float)(now - fpsTimer);
            std::snprintf(titleBuf, sizeof(titleBuf),
                          "BACKROOMS | FPS %.1f | pos (%.2f, %.2f, %.2f)",
                          fps, gCam.Position.x, gCam.Position.y, gCam.Position.z);
            glfwSetWindowTitle(window, titleBuf);
            frames = 0;
            fpsTimer = now;
            if (demoMode) std::printf("[title] %s\n", titleBuf);
        }

        if (demoMode && now - demoStart > demoSeconds) break;
    }

    if (demoMode) {
        std::printf("demo finished: %.1fs, final pos (%.2f, %.2f, %.2f), frames %d\n",
                    (float)(glfwGetTime() - demoStart), gCam.Position.x, gCam.Position.y,
                    gCam.Position.z, totalFrames);
    }

    glfwTerminate();
    return 0;
}
