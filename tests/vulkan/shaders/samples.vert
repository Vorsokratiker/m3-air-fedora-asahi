#version 450
/* A quad over the pixel; pos is the place in the pixel, as in the CTS case
 * frag_lib_varying_samples. */
layout(location = 0) out vec2 pos;
void main()
{
   vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
   gl_Position = vec4(p * 2 - 1, 0, 1);
   pos = p;
}
