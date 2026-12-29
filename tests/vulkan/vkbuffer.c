/* Buffer commands and descriptor kinds that vkcompute leaves out:
 * vkCmdFillBuffer, vkCmdUpdateBuffer, vkCmdCopyBuffer (odd sizes and offsets),
 * two descriptor sets, a uniform buffer, a dynamic offset, and dependent
 * dispatches in one command buffer. The CPU computes the expected result. */
#include "vkutil.h"

static const uint32_t mix_spv[] =
#include "mix.comp.h"
   ;

#define N     1024
#define STEPS 8
#define DYN   1024 /* bytes */

static VkBufferMemoryBarrier
barrier(VkBuffer b)
{
   return (VkBufferMemoryBarrier){
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                       VK_ACCESS_TRANSFER_READ_BIT |
                       VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT,
      .buffer = b,
      .size = VK_WHOLE_SIZE};
}

static void
sync_buffer(VkCommandBuffer cmd, VkBuffer b)
{
   VkBufferMemoryBarrier m = barrier(b);
   VkPipelineStageFlags s =
      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
   vkCmdPipelineBarrier(cmd, s, s | VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1,
                        &m, 0, NULL);
}

static int
compare(const char *what, const void *got, const void *want, size_t size)
{
   const uint8_t *g = got, *w = want;
   size_t wrong = 0, first = 0;
   for (size_t i = 0; i < size; i++) {
      if (g[i] != w[i] && !wrong++)
         first = i;
   }
   if (wrong)
      printf("%s: %zu of %zu bytes wrong, first at %zu: %02x, expected %02x\n",
             what, wrong, size, first, g[first], w[first]);
   else
      printf("%s: ok\n", what);
   return wrong != 0;
}

int
main(void)
{
   struct vk v;
   vk_open(&v, VK_QUEUE_COMPUTE_BIT);
   VkBufferUsageFlags use =
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   struct buf data = vk_buffer(&v, N * 4, use);
   struct buf src = vk_buffer(&v, N * 4 + DYN, use);
   struct buf ubo = vk_buffer(&v, 256, use);
   struct buf dst = vk_buffer(&v, N * 4, use);
   static uint32_t want[N], in[N + DYN / 4], params[16];
   static uint8_t copy[N * 4];
   int bad = 0;

   for (int i = 0; i < N + DYN / 4; i++)
      in[i] = i * 2654435761u;
   for (int i = 0; i < 16; i++)
      params[i] = i * 1000003;
   memcpy(src.map, in, sizeof in);
   memcpy(ubo.map, params, sizeof params);
   memset(data.map, 0xee, N * 4);
   memset(dst.map, 0x55, N * 4);

   /* 1: fill, update, copy. */
   VkCommandBuffer cmd = vk_begin(&v);
   vkCmdFillBuffer(cmd, data.buf, 0, VK_WHOLE_SIZE, 0x01020304);
   sync_buffer(cmd, data.buf);
   vkCmdFillBuffer(cmd, data.buf, 64, 260, 0xcafebabe);
   vkCmdUpdateBuffer(cmd, data.buf, 512, 64, params);
   sync_buffer(cmd, data.buf);
   VkBufferCopy regions[] = {{0, 0, 1024}, {61, 1501, 777}, {2000, 3000, 1}};
   vkCmdCopyBuffer(cmd, data.buf, dst.buf, 3, regions);
   sync_buffer(cmd, dst.buf);
   vk_run(&v, cmd);

   for (int i = 0; i < N; i++)
      want[i] = i >= 16 && i < 81 ? 0xcafebabe : 0x01020304;
   memcpy(want + 128, params, 64);
   memset(copy, 0x55, sizeof copy);
   for (int r = 0; r < 3; r++)
      memcpy(copy + regions[r].dstOffset, (char *)want + regions[r].srcOffset,
             regions[r].size);
   bad += compare("fill and update", data.map, want, sizeof want);
   bad += compare("copy", dst.map, copy, sizeof copy);

   /* 2: dependent dispatches with all descriptor kinds. */
   VkDescriptorSetLayoutBinding b0[] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
      {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutBinding b1 = {0,
                                      VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,
                                      1, VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo lci[2] = {
      {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
       .bindingCount = 2, .pBindings = b0},
      {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
       .bindingCount = 1, .pBindings = &b1}};
   VkDescriptorSetLayout sl[2];
   for (int i = 0; i < 2; i++)
      VK(vkCreateDescriptorSetLayout(v.dev, &lci[i], NULL, &sl[i]));
   VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 2, .pSetLayouts = sl,
      .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkShaderModule mod = vk_shader(&v, mix_spv, sizeof mix_spv);
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod,
                .pName = "main"},
      .layout = pl};
   VkPipeline pipe;
   VK(vkCreateComputePipelines(v.dev, VK_NULL_HANDLE, 1, &cpci, NULL, &pipe));

   VkDescriptorPoolSize sizes[3] = {
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1}};
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2,
      .poolSizeCount = 3, .pPoolSizes = sizes};
   VkDescriptorPool dp;
   VK(vkCreateDescriptorPool(v.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp, .descriptorSetCount = 2, .pSetLayouts = sl};
   VkDescriptorSet set[2];
   VK(vkAllocateDescriptorSets(v.dev, &ai, set));
   VkDescriptorBufferInfo bi[3] = {{data.buf, 0, VK_WHOLE_SIZE},
                                   {ubo.buf, 0, 64},
                                   {src.buf, 0, N * 4}};
   VkWriteDescriptorSet w[3];
   for (int i = 0; i < 3; i++)
      w[i] = (VkWriteDescriptorSet){
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set[i == 2], .dstBinding = i == 1, .descriptorCount = 1,
         .descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                  : b0[i].descriptorType,
         .pBufferInfo = &bi[i]};
   vkUpdateDescriptorSets(v.dev, 3, w, 0, NULL);

   cmd = vk_begin(&v);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   for (int s = 0; s < STEPS; s++) {
      uint32_t offset = s % 2 ? DYN : 0, push[2] = {0, 3 + s};
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 2,
                              set, 1, &offset);
      vkCmdPushConstants(cmd, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, push);
      vkCmdDispatch(cmd, N / 32, 1, 1);
      sync_buffer(cmd, data.buf);
      for (int i = 0; i < N; i++)
         want[i] = want[i] * push[1] + in[offset / 4 + (i ^ 31)] +
                   params[(i % 4) * 4 + (i / 32) % 4];
   }
   vk_run(&v, cmd);
   bad += compare("dependent dispatches", data.map, want, sizeof want);

   /* 3: more groups than one dispatch can have. */
   size_t big = 40 << 20;
   struct buf from = vk_buffer(&v, big, use), to = vk_buffer(&v, big, use);
   uint32_t *f = from.map, *t = to.map;
   for (size_t i = 0; i < big / 4; i++) {
      f[i] = i * 2654435761u;
      t[i] = 0;
   }
   cmd = vk_begin(&v);
   VkBufferCopy whole = {0, 0, big};
   vkCmdCopyBuffer(cmd, from.buf, to.buf, 1, &whole);
   sync_buffer(cmd, to.buf);
   vk_run(&v, cmd);
   bad += compare("large copy", to.map, from.map, big);
   cmd = vk_begin(&v);
   vkCmdFillBuffer(cmd, from.buf, 4, big - 4, 7);
   vkCmdFillBuffer(cmd, to.buf, 0, big, 7);
   sync_buffer(cmd, from.buf);
   sync_buffer(cmd, to.buf);
   vk_run(&v, cmd);
   bad += f[0] != 0;
   f[0] = 7;
   size_t wrong = 0;
   for (size_t i = 0; i < big / 4; i++)
      wrong += (f[i] != 7) + (t[i] != 7);
   printf("large fills: %zu words wrong\n", wrong);
   bad += wrong != 0;
   vk_buffer_free(&v, &from);
   vk_buffer_free(&v, &to);

   vkDestroyDescriptorPool(v.dev, dp, NULL);
   vkDestroyPipeline(v.dev, pipe, NULL);
   vkDestroyShaderModule(v.dev, mod, NULL);
   vkDestroyPipelineLayout(v.dev, pl, NULL);
   for (int i = 0; i < 2; i++)
      vkDestroyDescriptorSetLayout(v.dev, sl[i], NULL);
   vk_buffer_free(&v, &data);
   vk_buffer_free(&v, &src);
   vk_buffer_free(&v, &ubo);
   vk_buffer_free(&v, &dst);
   vk_close(&v);
   printf("%s vkbuffer\n", bad ? "FAIL" : "PASS");
   return bad != 0;
}
