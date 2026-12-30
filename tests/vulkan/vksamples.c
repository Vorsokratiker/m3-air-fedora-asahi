/* A render of one pixel without attachments, whose sample count comes from the
 * pipeline, optionally linked from libraries. The fragment shader interpolates
 * at each sample position.
 *
 *   vksamples [-l] SAMPLES MODE     -l: pipeline libraries
 *
 * Modes: 0 only count calls, 1 the first sample, 2 a loop over 4 samples,
 * 3 a loop with the count of a push constant that only stores, 4 that loop
 * with interpolation, 5 the same as a real loop (not unrolled), 6 that loop
 * that only stores. No loop runs more than 1000 rounds. 7 is the shader of the
 * CTS case, which hung the GPU: it is compiled and never submitted.
 */
#include <stdbool.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "samples.vert.h"
   ;
static const uint32_t fs[] =
#include "samples.frag.h"
   ;

static VkPipeline
library(struct vk *v, VkGraphicsPipelineCreateInfo gci, unsigned stages,
        unsigned first, unsigned count, bool ms,
        VkPipelineRenderingCreateInfo *ri)
{
   VkGraphicsPipelineLibraryCreateInfoEXT li = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
      .pNext = ri,
      .flags = stages};
   gci.pNext = &li;
   gci.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
   gci.stageCount = count;
   gci.pStages += first;
   if (!ms)
      gci.pMultisampleState = NULL;
   VkPipeline p;
   VK(vkCreateGraphicsPipelines(v->dev, 0, 1, &gci, NULL, &p));
   return p;
}

int
main(int argc, char **argv)
{
   const bool lib = argc > 1 && !strcmp(argv[1], "-l");
   if (argc != 3 + lib) {
      fprintf(stderr, "vksamples [-l] SAMPLES MODE\n");
      return 2;
   }
   const int samples = atoi(argv[1 + lib]), mode = atoi(argv[2 + lib]);

   VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl = {
      .sType =
         VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT,
      .graphicsPipelineLibrary = VK_TRUE};
   VkPhysicalDeviceVulkan13Features f13 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
      .pNext = lib ? &gpl : NULL,
      .dynamicRendering = VK_TRUE};
   vk_device_next = &f13;
   vk_api = VK_API_VERSION_1_3;
   const char *ext[] = {"VK_KHR_pipeline_library",
                        "VK_EXT_graphics_pipeline_library"};
   struct vk v;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT, NULL, 0, ext, lib ? 2 : 0);

   VkDescriptorSetLayoutBinding b[2] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT}};
   VkDescriptorSetLayoutCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 2,
      .pBindings = b};
   VkDescriptorSetLayout dl;
   VK(vkCreateDescriptorSetLayout(v.dev, &dci, NULL, &dl));
   VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &dl,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pr};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v.dev, &lci, NULL, &layout));
   VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
   VkDescriptorPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 1,
      .pPoolSizes = &size};
   VkDescriptorPool pool;
   VK(vkCreateDescriptorPool(v.dev, &pci, NULL, &pool));
   VkDescriptorSetAllocateInfo sai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &dl};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(v.dev, &sai, &set));
   struct buf calls = vk_buffer(&v, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct buf at = vk_buffer(&v, 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(calls.map, 0, 64);
   memset(at.map, 0, 1024);
   VkDescriptorBufferInfo bi[2] = {{calls.buf, 0, VK_WHOLE_SIZE},
                                   {at.buf, 0, VK_WHOLE_SIZE}};
   VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = set,
                             .descriptorCount = 1,
                             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                             .pBufferInfo = &bi[0]};
   vkUpdateDescriptorSets(v.dev, 1, &w, 0, NULL);
   w.dstBinding = 1;
   w.pBufferInfo = &bi[1];
   vkUpdateDescriptorSets(v.dev, 1, &w, 0, NULL);

   VkSpecializationMapEntry me = {0, 0, 4};
   VkSpecializationInfo si = {1, &me, 4, &mode};
   VkPipelineShaderStageCreateInfo st[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_VERTEX_BIT, vk_shader(&v, vs, sizeof vs), "main"},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_FRAGMENT_BIT, vk_shader(&v, fs, sizeof fs), "main",
       &si}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
   VkViewport vp = {0, 0, 1, 1, 0, 1};
   VkRect2D sc = {{0, 0}, {1, 1}};
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &vp,
      .scissorCount = 1,
      .pScissors = &sc};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = samples};
   VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
   VkPipelineRenderingCreateInfo ri = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
   VkGraphicsPipelineCreateInfo gci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .pNext = &ri,
      .stageCount = 2,
      .pStages = st,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vps,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pDepthStencilState = &ds,
      .pColorBlendState = &bs,
      .layout = layout};
   VkPipeline pipe;
   if (lib) {
      VkPipeline part[3] = {
         library(&v, gci,
                 VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT |
                    VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
                 0, 1, false, &ri),
         library(&v, gci, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
                 1, 1, false, &ri),
         library(&v, gci,
                 VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT,
                 0, 0, true, &ri)};
      VkPipelineLibraryCreateInfoKHR pl = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
         .libraryCount = 3,
         .pLibraries = part};
      VkGraphicsPipelineCreateInfo link = {
         .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
         .pNext = &pl,
         .layout = layout};
      VK(vkCreateGraphicsPipelines(v.dev, 0, 1, &link, NULL, &pipe));
   } else {
      VK(vkCreateGraphicsPipelines(v.dev, 0, 1, &gci, NULL, &pipe));
   }

   VkCommandBuffer cmd = vk_begin(&v);
   VkRenderingInfo info = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                           .renderArea = sc,
                           .layerCount = 1};
   vkCmdBeginRendering(cmd, &info);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                           &set, 0, NULL);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &samples);
   vkCmdDraw(cmd, 4, 1, 0, 0);
   vkCmdEndRendering(cmd);
   VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                         VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   if (mode == 7) {
      VK(vkEndCommandBuffer(cmd));
      printf("compiled, not submitted\n");
      return 0;
   }
   vk_run(&v, cmd);

   const int32_t *c = calls.map;
   const float *p = at.map;
   printf("samples %d mode %d%s: %d calls, count seen %d\n", samples, mode,
          lib ? " libraries" : "", c[0], c[1]);
   for (int i = 0; i < 16; i++)
      printf(" (%g %g)%s", p[2 * i], p[2 * i + 1], i % 4 == 3 ? "\n" : "");
   return !(c[0] >= 1 && c[0] <= samples && c[1] == samples);
}
