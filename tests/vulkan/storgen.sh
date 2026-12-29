#!/bin/sh
# Writes stor.h: both passes of stor.comp for every storage format.
# format  GLSL name  type prefix  kind  mask  step  32-bit float
table='R8G8B8A8_UNORM rgba8 - 0 0 .0041 0
R8G8B8A8_SNORM rgba8_snorm - 1 0 .0081 0
R8G8B8A8_UINT rgba8ui u 2 0xffu 0 0
R8G8B8A8_SINT rgba8i i 3 0 0 0
R16G16B16A16_SFLOAT rgba16f - 0 0 .001 0
R32_SFLOAT r32f - 0 0 1e-6 1
R32_UINT r32ui u 2 ~0u 0 0
R32_SINT r32i i 3 0 0 0
R32G32_SFLOAT rg32f - 1 0 1e-6 1
R32G32B32A32_SFLOAT rgba32f - 1 0 1e-6 1
R32G32B32A32_UINT rgba32ui u 2 ~0u 0 0
R16G16B16A16_SINT rgba16i i 3 0 0 0
B10G11R11_UFLOAT_PACK32 r11f_g11f_b10f - 0 0 .02 0
A2B10G10R10_UNORM_PACK32 rgb10_a2 - 0 0 .001 0
A2B10G10R10_UINT_PACK32 rgb10_a2ui u 2 uvec4(1023,1023,1023,3) 0 0
R8_UNORM r8 - 0 0 .0041 0
R8G8_SNORM rg8_snorm - 1 0 .0081 0
R8_UINT r8ui u 2 0xffu 0 0
R16_SFLOAT r16f - 0 0 .001 0
R16G16_UNORM rg16 - 0 0 .0001 0
R16G16B16A16_SNORM rgba16_snorm - 1 0 .0001 0
R16_UINT r16ui u 2 ~0u 0 0
R16G16_SFLOAT rg16f - 1 0 .001 0
R8G8_SINT rg8i i 3 0 0 0'
{
   echo "$table" | while read f q t k m s n; do
      [ $t = - ] && t=
      for p in 0 1; do
         glslangValidator -V --target-env vulkan1.0 -x -o stor.body \
            -DFMT=$q -DVEC=${t}vec4 -DIMAGE=${t}image2DArray \
            -DSAMPLER=${t}sampler2DArray -DKIND=$k "-DMASK=$m" -DPASS=$p shaders/stor.comp >&2 || exit 1
         echo "static const uint32_t stor_${q}_$p[] = {"; cat stor.body; echo "};"
      done
   done
   echo "static const struct { VkFormat f; const char *name; int kind; float step;"
   echo "   bool filter32; const uint32_t *code[2]; size_t size[2]; } formats[] = {"
   echo "$table" | while read f q t k m s n; do
      echo "{VK_FORMAT_$f, \"$q\", $k, $s, $n, {stor_${q}_0, stor_${q}_1}, {sizeof stor_${q}_0, sizeof stor_${q}_1}},"
   done
   echo "};"
} > stor.h.tmp && mv stor.h.tmp stor.h
rm -f stor.body
