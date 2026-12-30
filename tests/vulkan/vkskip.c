/* Conditions that hold for all, some or none of the lanes of a subgroup, in
 * loops, with break and continue, against the same program on the CPU. The
 * time shows whether the compiler skips code that no lane needs (mode 3: it
 * needs almost nothing). Usage: vkskip [rounds] */
#include "vkutil.h"
#include <time.h>

static const uint32_t code[] =
#include "skip.comp.h"
   ;
#define N (1u << 18)
static uint32_t *a;

static uint32_t
cpu(uint32_t i, uint32_t mode)
{
   uint32_t g = i / 32u, x = a[i & 4095u], s = x;
   uint32_t sel = mode == 0u ? g : mode == 1u ? i : mode == 2u ? 1u : 0u;
   for (uint32_t n = 0u; n < 12u; ++n) {
      uint32_t c = (sel + n) & 7u;
      if (c < 2u) {
         for (uint32_t k = 0u; k < 16u; ++k)
            s = s * 1664525u + a[(s ^ k) & 4095u];
         if ((s & 4u) != 0u) {
            s ^= a[(i + n) & 4095u];
            for (uint32_t k = 0u; k < 6u; ++k) {
               s += (s >> 3) * a[(s + k) & 4095u];
               if ((s & 15u) == 3u) break;
               s ^= s << 5;
            }
         } else {
            s += 77u * a[(s >> 4) & 4095u];
            s ^= s >> 7; s *= 48271u; s ^= s >> 11; s *= 69621u; s ^= s >> 9;
         }
         if (c == 1u && (s & 0x700u) == 0x300u) {
            s += a[n]; s ^= s >> 5; s *= 1103515245u; s ^= s >> 6;
            s *= 22695477u; s ^= s >> 13; s += a[n + 1u] * 3u;
            break;
         }
      } else if (c == 5u) {
         s += a[(s >> 2) & 4095u] ^ a[(s >> 9) & 4095u];
         if ((sel & 16u) != 0u) {
            s = s * 7u + a[(s >> 3) & 4095u];
            s ^= s >> 9; s *= 134775813u; s ^= s << 3; s += a[s & 63u];
            continue;
         }
         s ^= 0x5a5au;
      }
      s = s * 3u + n;
   }
   return s;
}

int
main(int argc, char **argv)
{
   const int rounds = argc > 1 ? atoi(argv[1]) : 3;
   struct vk v;
   vk_open(&v, VK_QUEUE_COMPUTE_BIT);
   struct buf in = vk_buffer(&v, 4096 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct buf out = vk_buffer(&v, N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   a = in.map;
   uint32_t seed = 12345;
   for (unsigned i = 0; i < 4096; i++)
      a[i] = seed = seed * 1664525u + 1013904223u;

   VkDescriptorSetLayoutBinding b[2];
   for (unsigned i = 0; i < 2; i++)
      b[i] = (VkDescriptorSetLayoutBinding){
         i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo slci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 2,
      .pBindings = b};
   VkDescriptorSetLayout sl;
   VK(vkCreateDescriptorSetLayout(v.dev, &slci, NULL, &sl));
   VkPushConstantRange pcr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &sl,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pcr};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = vk_shader(&v, code, sizeof(code)),
                .pName = "main"},
      .layout = pl};
   VkPipeline pipe;
   VK(vkCreateComputePipelines(v.dev, 0, 1, &cpci, NULL, &pipe));
   VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 1,
      .pPoolSizes = &ps};
   VkDescriptorPool dp;
   VK(vkCreateDescriptorPool(v.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp,
      .descriptorSetCount = 1,
      .pSetLayouts = &sl};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(v.dev, &dsai, &set));
   VkDescriptorBufferInfo bi[2] = {{in.buf, 0, VK_WHOLE_SIZE},
                                   {out.buf, 0, VK_WHOLE_SIZE}};
   for (unsigned i = 0; i < 2; i++) {
      VkWriteDescriptorSet w = {
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = i,
         .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .pBufferInfo = &bi[i]};
      vkUpdateDescriptorSets(v.dev, 1, &w, 0, NULL);
   }

   static const char *const what[] = {"whole subgroups", "single lanes",
                                      "all lanes", "all lanes, other path"};
   unsigned bad = 0;
   for (uint32_t mode = 0; mode < 4 && !bad; mode++) {
      double best = 1e9;
      for (int r = 0; r < rounds; r++) {
         memset(out.map, 0xaa, N * 4);
         VkCommandBuffer cmd = vk_begin(&v);
         vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
         vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1,
                                 &set, 0, NULL);
         vkCmdPushConstants(cmd, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &mode);
         vkCmdDispatch(cmd, N / 32, 1, 1);
         struct timespec t0, t1;
         clock_gettime(CLOCK_MONOTONIC, &t0);
         vk_run(&v, cmd);
         clock_gettime(CLOCK_MONOTONIC, &t1);
         const double ms =
            (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
         if (ms < best)
            best = ms;
      }
      const uint32_t *o = out.map;
      for (uint32_t i = 0; i < N; i++) {
         const uint32_t want = cpu(i, mode);
         if (o[i] != want && bad++ < 8)
            printf("mode %u [%u] = 0x%x, expected 0x%x\n", mode, i, o[i], want);
      }
      printf("%-22s %8.3f ms\n", what[mode], best);
   }
   printf("%s vkskip (%u wrong)\n", bad ? "FAIL" : "PASS", bad);
   return bad != 0;
}
