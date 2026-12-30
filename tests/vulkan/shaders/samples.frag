#version 450
/* No loop can run more than 1000 rounds, whatever the inputs are, except in
 * mode 7, the loop of the CTS case, which vksamples only compiles. */
layout(constant_id = 0) const int mode = 0;
layout(location = 0) in vec2 pos;
layout(push_constant) uniform P { int count; } pc;
layout(set = 0, binding = 0) buffer A { int calls; int seen; } a;
layout(set = 0, binding = 1) buffer B { vec2 at[]; } b;
void main()
{
   if (mode == 7) {
      const int id = atomicAdd(a.calls, 1);
      memoryBarrier();
      const int offset = pc.count * id;
      for (int i = 0; i < pc.count; ++i)
         b.at[offset + i] = interpolateAtSample(pos, i);
      return;
   }
   int call = atomicAdd(a.calls, 1);
   a.seen = pc.count;
   if (mode == 0)
      return;
   int first = (call & 3) * 4;
   if (mode == 1) {
      b.at[first] = interpolateAtSample(pos, 0);
   } else if (mode == 2) {
      for (int i = 0; i < 4; ++i)
         b.at[first + i] = interpolateAtSample(pos, i);
   } else if (mode == 3) {
      for (int i = 0; i < min(pc.count, 4); ++i)
         b.at[first + i] = vec2(i, 1);
   } else if (mode == 4) {
      for (int i = 0; i < min(pc.count, 4); ++i)
         b.at[first + i] = interpolateAtSample(pos, i);
   } else if (mode == 5) {
      /* Too long to be unrolled */
      for (int i = 0; i < min(pc.count, 1000); ++i)
         b.at[first + (i & 3)] = interpolateAtSample(pos, i & 3);
   } else {
      for (int i = 0; i < min(pc.count, 1000); ++i)
         b.at[first + (i & 3)] = vec2(i, 1);
   }
}
