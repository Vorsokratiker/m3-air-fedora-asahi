#version 450
/* Reads everything outside its bounds and writes down what it got. */
layout(location = 0) in vec4 a;     /* per vertex */
layout(location = 1) in vec4 b;     /* per vertex, 8 bit, w is there */
layout(location = 2) in uint c;     /* per instance */
layout(set = 0, binding = 0) buffer O { vec4 seen[]; };
layout(set = 0, binding = 1) uniform U { vec4 u[4096]; };
layout(set = 0, binding = 2) buffer S { vec4 s[]; };
void main()
{
   int at = (gl_InstanceIndex * 64 + gl_VertexIndex % 64) * 5;
   seen[at] = a;
   seen[at + 1] = b;
   seen[at + 2] = vec4(c, s.length(), 0, 1);
   seen[at + 3] = u[gl_VertexIndex];
   seen[at + 4] = s[gl_VertexIndex];
   s[gl_VertexIndex + 64] = vec4(9);
   gl_Position = vec4(-2, -2, 0, 1);
   gl_PointSize = 1;
}
