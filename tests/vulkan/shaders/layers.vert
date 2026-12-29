#version 450
#extension GL_EXT_multiview : require
/* 256x256 cells of 2x2 pixels. Colour, and so depth, depend on the cell, the
 * instance and the view; vklayers.c has the same function. */
layout(location = 0) flat out uvec3 value;
void main()
{
   uint cell = uint(gl_VertexIndex) / 6u, v = uint(gl_VertexIndex) % 6u;
   uint h = (cell * 7u + uint(gl_InstanceIndex) * 5u + uint(gl_ViewIndex) * 3u + 1u) * 2654435761u;
   uint z = (h >> 13) & 255u;
   value = uvec3(uint(gl_InstanceIndex), uint(gl_ViewIndex), z);
   vec2 at = vec2(cell & 255u, cell >> 8) +
             vec2(v == 1u || v == 2u || v == 4u, v == 2u || v == 4u || v == 5u);
   gl_Position = vec4(at / 128.0 - 1.0, float(z) / 256.0, 1.0);
}
