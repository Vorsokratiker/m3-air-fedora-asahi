#version 450
layout(location = 0) in vec4 color;
layout(location = 0) out uvec4 o0;
layout(location = 1) out uvec4 o1;
layout(location = 2) out uvec4 o2;
layout(location = 3) out uvec4 o3;
void main()
{
   uvec2 p = uvec2(gl_FragCoord.xy);
   o0 = uvec4(p, p.x ^ p.y, 3) & 0x7f;
   o1 = uvec4(p.yx * 3, p.x * p.y, 7) & 0x7f;
   o2 = uvec4(p.x * p.y, p, 1);
   o3 = uvec4(p.y, p.x, 5, 2);
}
