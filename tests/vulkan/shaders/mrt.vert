#version 450
layout(location = 0) out vec4 color;
void main()
{
   gl_PointSize = 5.0;
   vec2 p = vec2(gl_VertexIndex == 1 ? 0.9 : -0.9, gl_VertexIndex == 2 ? 0.9 : -0.9);
   color = vec4(p * 0.5 + 0.5, float(gl_InstanceIndex) * 0.5, 0.25 + 0.5 * float(gl_VertexIndex & 1));
   gl_Position = vec4(gl_InstanceIndex == 1 ? -p : p, 0.25 + 0.5 * color.x, 1.0);
}
