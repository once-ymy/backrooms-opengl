#version 330 core
// hud.frag —— 2D 叠加层（顶点色 + 透明度）
in vec3 vColor;
out vec4 FragColor;

void main()
{
    FragColor = vec4(vColor, 1.0);
}
