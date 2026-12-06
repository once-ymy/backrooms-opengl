// scene.h —— 场景生成：随机迷宫布局 + 地形起伏 + 程序化几何构建
#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <random>
#include <vector>
#include <glm/glm.hpp>

namespace br {

constexpr int   MW = 21;          // 网格列数（奇数，迷宫雕刻用奇数坐标）
constexpr int   MH = 21;          // 网格行数
constexpr float CELL = 3.0f;      // 每格边长（米）
constexpr float WALL_H = 3.0f;    // 层高（米）
constexpr float EYE = 1.62f;      // 视点高度

// 材质编号（传给片元着色器，用于程序化纹理分支）
enum Mat { MAT_WALL = 0, MAT_CARPET = 1, MAT_CEIL = 2, MAT_LAMP = 3, MAT_SHADOW = 4 };

struct Vertex {
    glm::vec3 pos;
    glm::vec3 nrm;
    glm::vec2 uv;
    float mat;
    float phase;   // 荧光灯相位（用于确定性闪烁），其它材质为 0
};

struct Lamp {
    glm::vec3 pos;
    float phase;
};

struct Level {
    std::vector<uint8_t> open;      // 1 = 可通行
    std::vector<uint8_t> noGo;      // 1 = 有剪影等占据，禁止进入
    std::vector<uint8_t> lampCell;  // 1 = 该格天花板有荧光灯
    std::vector<float>   elev;      // 每格地面高度
    std::vector<float>   nodeH;     // (MW+1)*(MH+1) 网格节点地面高度
    std::vector<Vertex>  verts;
    std::vector<Lamp>    lamps;

    glm::vec3 startPos {0.0f};
    float     startYaw = -90.0f;
    glm::vec3 silhouette {0.0f};
    bool      hasSilhouette = false;

    inline bool inBounds(int x, int z) const { return x >= 0 && x < MW && z >= 0 && z < MH; }
    inline bool isOpen(int x, int z) const { return inBounds(x, z) && open[z * MW + x]; }
    inline bool isWalkable(int x, int z) const { return isOpen(x, z) && !noGo[z * MW + x]; }
    inline float nodeAt(int i, int j) const { return nodeH[j * (MW + 1) + i]; }

    // 双线性插值得到任意世界坐标处的地面高度（用于相机贴地与坡面行走）
    float floorAt(float wx, float wz) const {
        float fx = wx / CELL, fz = wz / CELL;
        int i = (int)std::floor(fx), j = (int)std::floor(fz);
        i = std::clamp(i, 0, MW - 1);
        j = std::clamp(j, 0, MH - 1);
        float tx = std::clamp(fx - i, 0.0f, 1.0f);
        float tz = std::clamp(fz - j, 0.0f, 1.0f);
        float h00 = nodeAt(i, j), h10 = nodeAt(i + 1, j);
        float h01 = nodeAt(i, j + 1), h11 = nodeAt(i + 1, j + 1);
        return (h00 * (1 - tx) + h10 * tx) * (1 - tz) + (h01 * (1 - tx) + h11 * tx) * tz;
    }
};

// ---------------- 值噪声（用于地形起伏，纯整数哈希，结果可复现） ----------------
static inline float hash2f(int x, int z) {
    unsigned int h = (unsigned int)x * 374761393u + (unsigned int)z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFFu) / 16777215.0f;
}

static inline float vnoise2(float x, float z) {
    int ix = (int)std::floor(x), iz = (int)std::floor(z);
    float fx = x - (float)ix, fz = z - (float)iz;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fz = fz * fz * (3.0f - 2.0f * fz);
    float a = hash2f(ix, iz), b = hash2f(ix + 1, iz);
    float c = hash2f(ix, iz + 1), d = hash2f(ix + 1, iz + 1);
    return (a * (1 - fx) + b * fx) * (1 - fz) + (c * (1 - fx) + d * fx) * fz;
}

static inline void addQuad(std::vector<Vertex>& V,
                           glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                           glm::vec3 n, glm::vec2 uva, glm::vec2 uvb, glm::vec2 uvc, glm::vec2 uvd,
                           float mat, float phase = 0.0f) {
    Vertex v;
    v.nrm = n; v.mat = mat; v.phase = phase;
    v.pos = a; v.uv = uva; V.push_back(v);
    v.pos = b; v.uv = uvb; V.push_back(v);
    v.pos = c; v.uv = uvc; V.push_back(v);
    v.pos = a; v.uv = uva; V.push_back(v);
    v.pos = c; v.uv = uvc; V.push_back(v);
    v.pos = d; v.uv = uvd; V.push_back(v);
}

// ---------------- 布局生成 ----------------
inline void generate(Level& L, unsigned int seed) {
    std::mt19937 rng(seed);
    auto rnd = [&](int n) { return (int)(rng() % (unsigned int)std::max(1, n)); };
    auto rndf = [&]() { return (rng() % 100000) / 100000.0f; };

    L.open.assign(MW * MH, 0);
    L.noGo.assign(MW * MH, 0);
    L.lampCell.assign(MW * MH, 0);
    L.elev.assign(MW * MH, 0.0f);
    L.verts.clear();
    L.lamps.clear();

    // 1) 随机 DFS 迷宫：保证连通、多转角、多分支
    struct P { int x, z; };
    std::vector<P> stack;
    L.open[1 * MW + 1] = 1;
    stack.push_back({1, 1});
    const int dx[4] = {2, -2, 0, 0}, dz[4] = {0, 0, 2, -2};
    while (!stack.empty()) {
        P c = stack.back();
        int cand[4][2], n = 0;
        for (int k = 0; k < 4; ++k) {
            int nx = c.x + dx[k], nz = c.z + dz[k];
            if (nx > 0 && nx < MW - 1 && nz > 0 && nz < MH - 1 && !L.open[nz * MW + nx]) {
                cand[n][0] = nx; cand[n][1] = nz; ++n;
            }
        }
        if (n == 0) { stack.pop_back(); continue; }
        int pick = rnd(n);
        int nx = cand[pick][0], nz = cand[pick][1];
        L.open[nz * MW + nx] = 1;
        L.open[((c.z + nz) / 2) * MW + ((c.x + nx) / 2)] = 1;
        stack.push_back({nx, nz});
    }

    // 2) 打通部分死墙，形成环路与额外分支
    for (int z = 1; z < MH - 1; ++z)
        for (int x = 1; x < MW - 1; ++x) {
            if (L.open[z * MW + x]) continue;
            if (rndf() > 0.07f) continue;
            bool h = L.isOpen(x - 1, z) && L.isOpen(x + 1, z);
            bool v = L.isOpen(x, z - 1) && L.isOpen(x, z + 1);
            if (h || v) L.open[z * MW + x] = 1;
        }

    // 3) 挖出 1~2 个开阔房间（宽区），用于光照与小地图对照
    for (int r = 0; r < 1 + rnd(2); ++r) {
        int cx = 1 + rnd((MW - 4) / 2) * 2, cz = 1 + rnd((MH - 4) / 2) * 2;
        for (int z = cz - 1; z <= cz + 1; ++z)
            for (int x = cx - 1; x <= cx + 1; ++x)
                if (x > 0 && x < MW - 1 && z > 0 && z < MH - 1) L.open[z * MW + x] = 1;
    }

    // 4) 地形起伏：低频值噪声（多尺度）产生缓坡与平台，再做高差钳制保证可通行
    for (int z = 0; z < MH; ++z)
        for (int x = 0; x < MW; ++x) {
            if (!L.isOpen(x, z)) continue;
            float n1 = vnoise2(x * 0.115f + 3.0f, z * 0.115f + 8.0f) - 0.5f;
            float n2 = vnoise2(x * 0.26f + 17.0f, z * 0.26f + 5.0f) - 0.5f;
            L.elev[z * MW + x] = 2.0f * (0.85f * n1 + 0.35f * n2);
        }
    for (int pass = 0; pass < 4; ++pass) {
        for (int z = 0; z < MH; ++z)
            for (int x = 0; x < MW - 1; ++x) {
                if (!L.isOpen(x, z) || !L.isOpen(x + 1, z)) continue;
                float& a = L.elev[z * MW + x];
                float& b = L.elev[z * MW + x + 1];
                if (std::fabs(a - b) > 0.52f) { float m = (a + b) * 0.5f; a = m + 0.24f; b = m - 0.24f; }
            }
        for (int z = 0; z < MH - 1; ++z)
            for (int x = 0; x < MW; ++x) {
                if (!L.isOpen(x, z) || !L.isOpen(x, z + 1)) continue;
                float& a = L.elev[z * MW + x];
                float& b = L.elev[(z + 1) * MW + x];
                if (std::fabs(a - b) > 0.52f) { float m = (a + b) * 0.5f; a = m + 0.24f; b = m - 0.24f; }
            }
    }

    // 5) 全局节点高度 = 相邻可通行格高度的平均，使坡面连续
    L.nodeH.assign((MW + 1) * (MH + 1), 0.0f);
    for (int j = 0; j <= MH; ++j)
        for (int i = 0; i <= MW; ++i) {
            float s = 0.0f; int c = 0;
            for (int dz2 = -1; dz2 <= 0; ++dz2)
                for (int dx2 = -1; dx2 <= 0; ++dx2) {
                    int x = i + dx2, z = j + dz2;
                    if (L.isOpen(x, z)) { s += L.elev[z * MW + x]; ++c; }
                }
            L.nodeH[j * (MW + 1) + i] = c ? s / (float)c : 0.0f;
        }

    // 6) 荧光灯布置：带最小间距，保证至少 8 盏
    std::vector<glm::ivec2> chosen;
    auto tooClose = [&](int x, int z, int d) {
        for (auto& p : chosen) if (std::max(std::abs(p.x - x), std::abs(p.y - z)) <= d) return true;
        return false;
    };
    for (int z = 1; z < MH - 1; ++z)
        for (int x = 1; x < MW - 1; ++x)
            if (L.isOpen(x, z) && rndf() < 0.30f && !tooClose(x, z, 2)) {
                chosen.push_back({x, z});
                L.lampCell[z * MW + x] = 1;
            }
    while ((int)chosen.size() < 8) {
        int x = 1 + rnd(MW - 2), z = 1 + rnd(MH - 2);
        if (!L.isOpen(x, z) || L.lampCell[z * MW + x]) continue;
        chosen.push_back({x, z});
        L.lampCell[z * MW + x] = 1;
    }
    for (auto& p : chosen) {
        float fx = (p.x + 0.5f) * CELL, fz = (p.y + 0.5f) * CELL;
        float y = L.floorAt(fx, fz) + WALL_H - 0.30f;
        L.lamps.push_back({glm::vec3(fx, y, fz), rndf() * 100.0f});
    }

    // 7) 起点：最靠角落的格子，朝向走廊
    L.startPos = glm::vec3(1.5f * CELL, 0, 1.5f * CELL);
    L.startYaw = -90.0f;
    if (!L.isOpen(1, 1)) {
        for (int z = 1; z < MH - 1 && !L.isOpen(1, 1); ++z)
            for (int x = 1; x < MW - 1; ++x)
                if (L.isOpen(x, z)) { L.startPos = glm::vec3((x + .5f) * CELL, 0, (z + .5f) * CELL); break; }
    }
    {
        int sx = (int)(L.startPos.x / CELL), sz = (int)(L.startPos.z / CELL);
        if (L.isOpen(sx + 1, sz) && !L.isOpen(sx, sz + 1)) L.startYaw = 0.0f;
        else if (L.isOpen(sx, sz + 1)) L.startYaw = 90.0f;
    }

    // 8) 收拾一个死胡同格子放"远处剪影"（低恐元素，玩家不可进入以避穿模）
    int bestX = -1, bestZ = -1, bestScore = -1;
    for (int z = 2; z < MH - 2; ++z)
        for (int x = 2; x < MW - 2; ++x) {
            if (!L.isOpen(x, z)) continue;
            int n = L.isOpen(x - 1, z) + L.isOpen(x + 1, z) + L.isOpen(x, z - 1) + L.isOpen(x, z + 1);
            if (n != 1) continue;
            int score = (int)(glm::length(glm::vec2((x + .5f) * CELL - L.startPos.x,
                                                    (z + .5f) * CELL - L.startPos.z)));
            if (score > bestScore) { bestScore = score; bestX = x; bestZ = z; }
        }
    if (bestX > 0) {
        float fx = (bestX + 0.5f) * CELL, fz = (bestZ + 0.5f) * CELL;
        L.silhouette = glm::vec3(fx, L.floorAt(fx, fz), fz);
        L.hasSilhouette = true;
        L.noGo[bestZ * MW + bestX] = 1;
    }

    // ---------------- 几何构建 ----------------
    const float uvs = 0.35f;   // 世界坐标 -> UV 缩放
    for (int z = 0; z < MH; ++z)
        for (int x = 0; x < MW; ++x) {
            if (!L.isOpen(x, z)) continue;
            int i = x, j = z;
            float x0 = x * CELL, x1 = (x + 1) * CELL;
            float z0 = z * CELL, z1 = (z + 1) * CELL;
            float h00 = L.nodeAt(i, j), h10 = L.nodeAt(i + 1, j);
            float h01 = L.nodeAt(i, j + 1), h11 = L.nodeAt(i + 1, j + 1);

            glm::vec3 f00(x0, h00, z0), f10(x1, h10, z0), f11(x1, h11, z1), f01(x0, h01, z1);

            // 地面（地毯）
            glm::vec3 e1 = f10 - f00, e2 = f01 - f00;
            glm::vec3 fn = glm::normalize(glm::cross(e2, e1));
            if (fn.y < 0) fn = -fn;
            addQuad(L.verts, f00, f10, f11, f01, fn,
                    glm::vec2(x0, z0) * uvs, glm::vec2(x1, z0) * uvs,
                    glm::vec2(x1, z1) * uvs, glm::vec2(x0, z1) * uvs, MAT_CARPET);

            // 天花板
            glm::vec3 c00 = f00 + glm::vec3(0, WALL_H, 0), c10 = f10 + glm::vec3(0, WALL_H, 0);
            glm::vec3 c11 = f11 + glm::vec3(0, WALL_H, 0), c01 = f01 + glm::vec3(0, WALL_H, 0);
            addQuad(L.verts, c00, c01, c11, c10, glm::vec3(0, -1, 0),
                    glm::vec2(x0, z0) * uvs, glm::vec2(x0, z1) * uvs,
                    glm::vec2(x1, z1) * uvs, glm::vec2(x1, z0) * uvs, MAT_CEIL);

            // 荧光灯面板
            if (L.lampCell[z * MW + x]) {
                float ph = 0.0f;
                for (auto& lp : L.lamps)
                    if (std::abs(lp.pos.x - (x + .5f) * CELL) < 0.01f && std::abs(lp.pos.z - (z + .5f) * CELL) < 0.01f)
                        ph = lp.phase;
                bool alongX = !L.isOpen(x, z - 1) || !L.isOpen(x, z + 1);
                float hl = 1.35f, hw = 0.45f;
                float y = (h00 + h10 + h01 + h11) * 0.25f + WALL_H - 0.04f;
                float cxw = (x0 + x1) * 0.5f, czw = (z0 + z1) * 0.5f;
                float ax = alongX ? hl : hw, az = alongX ? hw : hl;
                glm::vec3 p0(cxw - ax, y, czw - az), p1(cxw + ax, y, czw - az);
                glm::vec3 p2(cxw + ax, y, czw + az), p3(cxw - ax, y, czw + az);
                addQuad(L.verts, p0, p1, p2, p3, glm::vec3(0, -1, 0),
                        glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(1, 1), glm::vec2(0, 1), MAT_LAMP, ph);
            }

            // 四面墙
            struct Edge { int nx, nz; };
            const Edge E[4] = {{x + 1, z}, {x - 1, z}, {x, z + 1}, {x, z - 1}};
            for (int k = 0; k < 4; ++k) {
                if (L.isOpen(E[k].nx, E[k].nz)) continue;
                if (k == 0) {   // +X 面
                    glm::vec3 b0(x1, h10, z0), b1(x1, h11, z1);
                    glm::vec3 t0 = b0 + glm::vec3(0, WALL_H, 0), t1 = b1 + glm::vec3(0, WALL_H, 0);
                    addQuad(L.verts, b0, b1, t1, t0, glm::vec3(-1, 0, 0),
                            glm::vec2(z0, 0) * uvs, glm::vec2(z1, 0) * uvs,
                            glm::vec2(z1, WALL_H) * uvs, glm::vec2(z0, WALL_H) * uvs, MAT_WALL);
                } else if (k == 1) { // -X 面
                    glm::vec3 b0(x0, h00, z0), b1(x0, h01, z1);
                    glm::vec3 t0 = b0 + glm::vec3(0, WALL_H, 0), t1 = b1 + glm::vec3(0, WALL_H, 0);
                    addQuad(L.verts, b0, b1, t1, t0, glm::vec3(1, 0, 0),
                            glm::vec2(z0, 0) * uvs, glm::vec2(z1, 0) * uvs,
                            glm::vec2(z1, WALL_H) * uvs, glm::vec2(z0, WALL_H) * uvs, MAT_WALL);
                } else if (k == 2) { // +Z 面
                    glm::vec3 b0(x0, h01, z1), b1(x1, h11, z1);
                    glm::vec3 t0 = b0 + glm::vec3(0, WALL_H, 0), t1 = b1 + glm::vec3(0, WALL_H, 0);
                    addQuad(L.verts, b0, b1, t1, t0, glm::vec3(0, 0, -1),
                            glm::vec2(x0, 0) * uvs, glm::vec2(x1, 0) * uvs,
                            glm::vec2(x1, WALL_H) * uvs, glm::vec2(x0, WALL_H) * uvs, MAT_WALL);
                } else {            // -Z 面
                    glm::vec3 b0(x0, h00, z0), b1(x1, h10, z0);
                    glm::vec3 t0 = b0 + glm::vec3(0, WALL_H, 0), t1 = b1 + glm::vec3(0, WALL_H, 0);
                    addQuad(L.verts, b0, b1, t1, t0, glm::vec3(0, 0, 1),
                            glm::vec2(x0, 0) * uvs, glm::vec2(x1, 0) * uvs,
                            glm::vec2(x1, WALL_H) * uvs, glm::vec2(x0, WALL_H) * uvs, MAT_WALL);
                }
            }
        }

    // 剪影：由若干矩形拼出的人形（头/肩/躯干/四肢），静止不动
    if (L.hasSilhouette) {
        glm::vec3 p = L.silhouette;
        struct Part { float u0, u1, v0, v1; };
        const Part parts[] = {
            {-0.085f, 0.085f, 1.58f, 1.74f},   // 头
            {-0.045f, 0.045f, 1.50f, 1.58f},   // 颈
            {-0.200f, 0.200f, 0.78f, 1.50f},   // 躯干
            {-0.262f, -0.200f, 0.58f, 1.46f},  // 左臂
            { 0.200f,  0.262f, 0.58f, 1.46f},  // 右臂
            {-0.150f, -0.020f, 0.00f, 0.80f},  // 左腿
            { 0.020f,  0.150f, 0.00f, 0.80f},  // 右腿
        };
        for (int k = 0; k < 2; ++k) {
            glm::vec3 dir = (k == 0) ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
            glm::vec3 up(0, 1, 0);
            for (const Part& q : parts) {
                glm::vec3 a = p + dir * q.u0 + up * q.v0;
                glm::vec3 b = p + dir * q.u1 + up * q.v0;
                glm::vec3 c = p + dir * q.u1 + up * q.v1;
                glm::vec3 d = p + dir * q.u0 + up * q.v1;
                addQuad(L.verts, a, b, c, d, glm::vec3(0, 0, 1),
                        glm::vec2(q.u0, q.v0), glm::vec2(q.u1, q.v0),
                        glm::vec2(q.u1, q.v1), glm::vec2(q.u0, q.v1), MAT_SHADOW);
            }
        }
    }
}

} // namespace br
