#version 330 core
// scene.frag —— 程序化材质（壁纸 / 地毯 / 天花板 / 荧光灯）+ 点光源 + 指数雾
// 所有纹理均在运行时由噪声/周期函数生成，不读取任何外部图片
in vec3  vWorld;
in vec3  vNrm;
in vec2  vUV;
in float vMat;
in float vPhase;

out vec4 FragColor;

#define MAX_LIGHTS 8
#define UV_SCALE 0.35

uniform int   uLightCount;
uniform vec3  uLightPos[MAX_LIGHTS];
uniform vec3  uLightColor[MAX_LIGHTS];
uniform float uLightPower[MAX_LIGHTS];
uniform vec3  uCamPos;
uniform float uTime;
uniform float uFogDensity;
uniform vec3  uFogColor;

// ---------- 哈希与噪声 ----------
float hash11(float p)
{
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

float hash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float vnoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p)
{
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { s += a * vnoise(p); p *= 2.03; a *= 0.5; }
    return s;
}

// ---------- 低恐：荧光灯"呼吸式"闪烁（无全屏强闪，仅缓慢起伏 + 偶发轻压暗） ----------
float flicker(float ph, float t)
{
    float s = 0.90 + 0.06 * sin(t * 2.7 + ph * 6.2831) + 0.04 * sin(t * 7.3 + ph * 3.1);
    float g = hash11(floor(t * 4.0) + ph * 13.0);
    if (g > 0.94) s *= 0.70;
    return s;
}

// ---------- 程序化材质（m 为以米为单位的墙面坐标） ----------
vec3 wallpaper(vec2 m)
{
    vec3 base = vec3(0.74, 0.67, 0.37);                 // 泛黄的旧墙纸
    float stripes = 0.5 + 0.5 * sin(m.x * 44.0);        // 约 14cm 一组竖条
    float fine    = 0.5 + 0.5 * sin(m.x * 230.0);       // 细织纹
    vec3 col = base * (0.90 + 0.10 * smoothstep(0.25, 0.85, stripes) + 0.04 * fine);

    float stain = fbm(vec2(m.x * 0.55, m.y * 0.8) + 3.0);
    col *= 0.76 + 0.42 * stain * stain;                 // 大块泛黄污渍

    float drip = smoothstep(0.58, 0.95, fbm(vec2(m.x * 6.0, m.y * 0.30)));
    col *= 1.0 - 0.28 * drip;                           // 竖向水渍

    float foot = smoothstep(1.25, 0.0, m.y);
    col *= 1.0 - 0.24 * foot;                           // 墙脚潮湿变暗

    float mould = smoothstep(0.60, 0.95, fbm(vec2(m.x * 2.2, m.y * 2.2) + 7.0))
                * (1.0 - smoothstep(0.15, 1.3, m.y));
    col = mix(col, col * vec3(0.55, 0.52, 0.40), mould * 0.7);   // 底部霉斑
    return col;
}

vec3 carpet(vec2 m)
{
    vec3 base = vec3(0.35, 0.28, 0.16);                 // 潮湿的地毯
    float n = fbm(m * 4.5);
    vec3 col = base * (0.72 + 0.52 * n);
    float weave = 0.5 + 0.5 * sin(m.x * 52.0) * sin(m.y * 52.0);
    col *= 0.93 + 0.14 * weave;
    float stain = smoothstep(0.58, 0.80, fbm(m * 0.6 + 13.0));
    col = mix(col, col * 0.42, stain);                  // 不规则污渍
    return col;
}

vec3 ceilingTile(vec2 m)
{
    vec3 base = vec3(0.80, 0.78, 0.64);
    float n = fbm(m * 3.0);
    vec3 col = base * (0.90 + 0.16 * n);
    vec2 t = abs(fract(m / 1.2) - 0.5);                 // 1.2m 见方的吊顶板
    float line = smoothstep(0.455, 0.50, max(t.x, t.y));
    col = mix(col, vec3(0.22, 0.22, 0.19), line * 0.8);
    return col;
}

void main()
{
    int mat = int(vMat + 0.5);
    vec3 N = normalize(vNrm);
    vec2 m = vUV / UV_SCALE;                            // 世界尺寸（米）

    if (mat == 3) {
        // 荧光灯面板：自发光，与光照同步闪烁
        float f = flicker(vPhase, uTime);
        float edge = 1.0 - 0.35 * smoothstep(0.25, 0.5, max(abs(vUV.x - 0.5), abs(vUV.y - 0.5)));
        FragColor = vec4(vec3(1.0, 0.98, 0.90) * (2.4 * f * edge), 1.0);
        return;
    }

    vec3 albedo;
    vec3 ambient;
    if (mat == 4) {
        albedo  = vec3(0.010, 0.010, 0.012);            // 剪影：几乎纯黑
        ambient = vec3(0.012);
    } else if (mat == 1) {
        albedo  = carpet(m);
        ambient = vec3(0.055, 0.058, 0.060);
    } else if (mat == 2) {
        albedo  = ceilingTile(m);
        ambient = vec3(0.420, 0.420, 0.380);            // 天花板接受大量漫反射（人工补光）
    } else {
        albedo  = wallpaper(m);
        ambient = vec3(0.060, 0.062, 0.066);
    }

    // ---------- 点光源（荧光灯位置，按距离衰减） ----------
    vec3 lit = vec3(0.0);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 Ld = uLightPos[i] - vWorld;
        float d = length(Ld);
        vec3 L = Ld / max(d, 0.0001);
        float att = 1.0 / (1.0 + 0.11 * d + 0.040 * d * d);
        float lam = abs(dot(N, L));                     // 双面照明
        lit += uLightColor[i] * uLightPower[i] * att * lam;
    }

    vec3 col = albedo * (ambient + lit);
    col = col / (1.0 + col * 0.25);                     // 柔和色调映射，防过曝

    // ---------- 指数雾 ----------
    float dist = length(vWorld - uCamPos);
    float fog = exp(-pow(dist * uFogDensity, 2.0));
    col = mix(uFogColor, col, clamp(fog, 0.0, 1.0));

    col += (hash21(gl_FragCoord.xy + uTime) - 0.5) * 0.010;   // 抑制暗部色带

    FragColor = vec4(col, 1.0);
}
