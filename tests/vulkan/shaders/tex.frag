#version 450
/* Four quadrants: nearest + repeat, linear sRGB, separate image and sampler
 * with a white border, texel fetch + size query mixed with the vertex colour. */
layout(set = 0, binding = 0) uniform sampler2D a[2];
layout(set = 1, binding = 0) uniform texture2D t;
layout(set = 1, binding = 3) uniform sampler s;
layout(location = 0) in vec3 color;
layout(location = 0) out vec4 o;
void main() {
   vec2 p = gl_FragCoord.xy / 128.0;
   vec2 q = fract(p);
   vec4 c0 = textureLod(a[0], q * 3.0 - 1.0, 0.0);
   vec4 c1 = texture(a[1], p);
   vec4 c2 = textureLod(sampler2D(t, s), q * 2.0 - 0.5, 0.0);
   c2.rgb = mix(c2.rgb, c2.aaa, 0.25); /* shows a border's alpha, too */
   vec4 c3 = texelFetch(a[0], ivec2(q * vec2(textureSize(a[0], 0))), 0);
   c3.rgb = mix(c3.rgb, color, 0.25);
   o = p.y < 1.0 ? (p.x < 1.0 ? c0 : c1) : (p.x < 1.0 ? c2 : c3);
   o.a = 1.0;
}
