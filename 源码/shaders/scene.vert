#version 330 core
// scene.vert —— 场景几何顶点着色器（从磁盘读取，禁止内联在 cpp 中）
layout(location = 0) in vec3  aPos;
layout(location = 1) in vec3  aNrm;
layout(location = 2) in vec2  aUV;
layout(location = 3) in float aMat;
layout(location = 4) in float aPhase;

uniform mat4 uView;
uniform mat4 uProj;

out vec3  vWorld;
out vec3  vNrm;
out vec2  vUV;
out float vMat;
out float vPhase;

void main()
{
    vWorld = aPos;
    vNrm   = aNrm;
    vUV    = aUV;
    vMat   = aMat;
    vPhase = aPhase;
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
