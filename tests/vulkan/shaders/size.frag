#version 450
layout(push_constant) uniform P { vec4 color; float z; };
layout(location = 0) out vec4 o;
void main() { o = color; }
