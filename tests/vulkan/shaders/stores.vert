#version 450
/* A square over the whole target per instance, farther away each time (or
 * nearer, BACKWARDS). */
layout(constant_id = 0) const int MODE = 0;
layout(constant_id = 1) const bool BACKWARDS = false;
layout(set = 0, binding = 1) buffer V { uint seen[]; };
layout(location = 0) flat out int inst;
layout(location = 1) out vec2 uv;
void main()
{
   const vec2 p[6] = {vec2(0, 0), vec2(1, 0), vec2(0, 1),
                      vec2(1, 0), vec2(0, 1), vec2(1, 1)};
   inst = gl_InstanceIndex;
   uv = p[gl_VertexIndex];
   float z = 0.25 + 0.125 * (BACKWARDS ? 2 - inst : inst);
   gl_Position = vec4(uv * 2 - 1, z, 1);
   if (MODE == 9)
      seen[inst * 6 + gl_VertexIndex] = 1000 + inst * 6 + gl_VertexIndex;
}
