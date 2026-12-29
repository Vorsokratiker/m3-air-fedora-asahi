#version 450
layout(location = 0) in vec4 color;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;
void main()
{
   o0 = color;
   o1 = color.brga;
   o2 = color * 2.0 - 0.5;
   o3 = 1.0 - color;
}
