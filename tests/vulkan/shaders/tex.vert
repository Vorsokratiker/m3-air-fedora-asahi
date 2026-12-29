#version 450
/* A triangle over the whole target; its colour comes from a texture. */
layout(set = 0, binding = 0) uniform sampler2D a[2];
layout(location = 0) out vec3 color;
void main() {
   vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
   gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
   color = textureLod(a[0], (vec2(gl_VertexIndex, 0) + 0.5) / vec2(5, 3), 0.0).rgb;
}
