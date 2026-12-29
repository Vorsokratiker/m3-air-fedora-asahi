/* One dispatch writes index * 3 + 1 into a buffer; checked on the CPU.
 * The factors come from push constants (3) and a uniform buffer (1), so the
 * three kinds of buffer binding are covered. Usage: vkcompute [rounds] */
#include "vkutil.h"
static const uint32_t cs[] =
#include "index3.comp.h"
   ;

#define N     4096
#define GUARD 16

int
main(int argc, char **argv)
{
   int rounds = argc > 1 ? atoi(argv[1]) : 1;
   struct vk v;
   vk_open(&v, VK_QUEUE_COMPUTE_BIT);

   struct buf out =
      vk_buffer(&v, (N + GUARD) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct buf ubo = vk_buffer(&v, 16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);

   VkDescriptorSetLayoutBinding bind[2] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
      {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo slci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 2,
      .pBindings = bind};
   VkDescriptorSetLayout sl;
   VK(vkCreateDescriptorSetLayout(v.dev, &slci, NULL, &sl));
   VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &sl,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));

   VkShaderModule mod = vk_shader(&v, cs, sizeof cs);
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = mod,
                .pName = "main"},
      .layout = pl};
   VkPipeline pipe;
   VK(vkCreateComputePipelines(v.dev, VK_NULL_HANDLE, 1, &cpci, NULL, &pipe));

   VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = sizes};
   VkDescriptorPool dp;
   VK(vkCreateDescriptorPool(v.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp,
      .descriptorSetCount = 1,
      .pSetLayouts = &sl};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(v.dev, &dsai, &set));
   VkDescriptorBufferInfo bi[2] = {{out.buf, 0, N * 4}, {ubo.buf, 0, 16}};
   VkWriteDescriptorSet w[2] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = set,
       .dstBinding = 0,
       .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
       .pBufferInfo = &bi[0]},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = set,
       .dstBinding = 1,
       .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
       .pBufferInfo = &bi[1]}};
   vkUpdateDescriptorSets(v.dev, 2, w, 0, NULL);

   uint32_t bad = 0;
   uint32_t *res = out.map;
   for (int r = 0; r < rounds; r++) {
      /* Another factor every round, so stale results are seen. */
      uint32_t mul = 3 + r, add = 1 + r;
      memset(ubo.map, 0, 16);
      memcpy(ubo.map, &add, 4);
      for (uint32_t i = 0; i < N + GUARD; i++)
         res[i] = 0xdeadbeef;

      VkCommandBuffer cmd = vk_begin(&v);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1,
                              &set, 0, NULL);
      vkCmdPushConstants(cmd, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &mul);
      vkCmdDispatch(cmd, N / 64, 1, 1);
      VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0,
                           NULL);
      vk_run(&v, cmd);

      for (uint32_t i = 0; i < N + GUARD; i++) {
         uint32_t want = i < N ? i * mul + add : 0xdeadbeef;
         if (res[i] != want && bad++ < 8)
            printf("round %d [%u] = 0x%x, expected 0x%x\n", r, i, res[i], want);
      }
      if (bad)
         break;
   }

   vkDestroyDescriptorPool(v.dev, dp, NULL);
   vkDestroyPipeline(v.dev, pipe, NULL);
   vkDestroyShaderModule(v.dev, mod, NULL);
   vkDestroyPipelineLayout(v.dev, pl, NULL);
   vkDestroyDescriptorSetLayout(v.dev, sl, NULL);
   vk_buffer_free(&v, &out);
   vk_buffer_free(&v, &ubo);
   vk_close(&v);
   printf("%s vkcompute (%u wrong)\n", bad ? "FAIL" : "PASS", bad);
   return bad != 0;
}
