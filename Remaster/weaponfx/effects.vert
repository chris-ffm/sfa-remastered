#version 330 core
layout(location = 0) in vec3 a_pos; layout(location = 1) in vec2 a_uv;
uniform mat4 u_face; uniform mat4 u_proj;
out vec2 v_uv; out float v_w;
void main() {
    gl_Position = u_proj * (u_face * vec4(a_pos, 1.0));
    v_w = gl_Position.w;
    v_uv = a_uv;
}
