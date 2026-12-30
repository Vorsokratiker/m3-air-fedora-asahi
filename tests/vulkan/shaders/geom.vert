#version 450
// Small triangles all over the target
layout(push_constant) uniform P { float size; };
void main()
{
   const uint t = gl_VertexIndex / 3, c = gl_VertexIndex % 3;
   const vec2 p = vec2((t * 7919u) % 1021u, (t * 104729u) % 1019u) / 1020.0;
   gl_Position = vec4(p * 2.0 - 1.0 + vec2(c == 1, c == 2) * size, fract(t * 0.013), 1);
}
