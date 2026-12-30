#version 450
/* The steps towards the vertex shader that runs a geometry shader. */
layout(constant_id = 0) const int MODE = 0;
layout(set = 0, binding = 0) readonly buffer P {
   uint prims, verts, outputs, pad;
   vec4 data[];
};
layout(location = 0) out vec4 color;
void main()
{
   uint i = gl_VertexIndex, inst = gl_InstanceIndex, at = 0;
   if (MODE >= 6) {
      /* The order of a geometry shader without loops. */
      at = ((inst / prims) * verts + inst % prims) * bitCount(outputs);
      vec4 p = data[at], c = data[at + bitCount(outputs & 0xffff)];
      if (i == 1) p.y += 1.8;
      if (i == 2 || i == 3) p.x += 0.4;
      if (i == 3) p.y += 1.8;
      if (i == 4 || i == 5) p.x += 0.8;
      if (i == 5) p.y += 1.8;
      if (i == 6 || i == 7) p.x += 1.2;
      if (i == 7) p.y += 1.8;
      if (i == 8 || i == 9) p.x += 1.6;
      if (i == 9) p.y += 1.8;
      gl_Position = p;
      color = c;
      return;
   }
   vec4 pos = vec4(-0.9, -0.9, 0, 1), col = vec4(1);
   if (MODE >= 2)
      at = inst;
   if (MODE >= 3)
      at = (inst / prims) * verts;
   if (MODE >= 4)
      at += inst % prims;
   if (MODE >= 5)
      at *= bitCount(outputs);
   if (MODE >= 1) {
      pos = data[at];
      col = data[at + 1];
   }
   color = col;
   gl_Position = pos + vec4(0.4 * (i / 2), 1.8 * (i & 1), 0, 0);
}
