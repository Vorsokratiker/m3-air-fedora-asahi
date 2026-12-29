#version 450
layout(location = 0) in vec2 cell;   /* per instance */
layout(location = 0) out vec4 color;
void main()
{
   int corner = gl_VertexIndex % 3;
   vec2 p = cell + vec2(corner & 1, corner >> 1) * 0.11;
   gl_Position = vec4(p, 0.5, 1.0);
   color = vec4(float(gl_VertexIndex & 15) / 15.0,
                float(gl_InstanceIndex & 63) / 63.0, 0.5, 1.0);
}
