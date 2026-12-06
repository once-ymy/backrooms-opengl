#version 330 core
// hud.vert —— 俯视小地图等 2D 叠加层（像素坐标）
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec3 aColor;

uniform mat4 uOrtho;

out vec3 vColor;

void main()
{
    vColor = aColor;
    gl_Position = uOrtho * vec4(aPos, 0.0, 1.0);
}
