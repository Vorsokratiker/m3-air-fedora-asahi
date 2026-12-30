#version 450
#ifdef EARLY
layout(early_fragment_tests) in;
#endif
/* 0 store, 1 count, 2 discard then count, 3 count then discard,
 * 4 image store, 5 image count, 9 nothing */
layout(constant_id = 0) const int MODE = 0;
layout(set = 0, binding = 0) buffer C { uint count[]; };
layout(set = 0, binding = 2, r32ui) uniform uimage2D img;
layout(location = 0) flat in int inst;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 color;
void main()
{
   ivec2 p = ivec2(gl_FragCoord.xy);
   bool odd = ((p.x ^ p.y) & 1) == 1;
   int at = p.y * 64 + p.x;
   /* The derivative makes helper invocations run. */
   color = vec4((inst + 1) / 255.0, 0, dFdx(uv.x) * 64, 1);
   if (MODE == 2 && odd)
      discard;
   if (MODE == 0)
      count[at] = 0x10000u | uint(p.y) << 8 | uint(p.x);
   if (MODE >= 1 && MODE <= 3)
      atomicAdd(count[at], 1u);
   if (MODE == 4)
      imageStore(img, p, uvec4(0x10000u | uint(p.y) << 8 | uint(p.x)));
   if (MODE == 5)
      imageAtomicAdd(img, p, 1u);
   if (MODE == 3 && odd)
      discard;
}
