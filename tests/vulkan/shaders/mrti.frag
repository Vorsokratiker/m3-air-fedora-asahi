#version 450
layout(location = 0) in vec4 color;
layout(location = 0) out ivec4 o0;
layout(location = 1) out ivec4 o1;
layout(location = 2) out ivec4 o2;
layout(location = 3) out ivec4 o3;
void main()
{
   ivec2 p = ivec2(gl_FragCoord.xy) - 50;
   o0 = ivec4(p, p.x ^ p.y, 3) & 0x7f;
   o1 = ivec4(p.yx * 3, p.x * p.y, 7) & 0x7f;
   o2 = ivec4(p.x * p.y, p, 1);
   o3 = ivec4(p.y, p.x, 5, 2);
}
