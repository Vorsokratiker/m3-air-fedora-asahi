/* Indirect dispatches and draws. Prints the counters of the dispatches, which
 * are checked here, and writes a picture to compare with another driver.
 *
 *   vkindirect CASE [OUT.ppm]
 *
 *   0  dispatch, group counts written by the CPU
 *   1  the same, group counts written by a shader in the same submission
 *   2  one draw                     3  instances, first vertex and instance
 *   4  indexed, with offsets        5  four draws from one buffer
 *   6  like 4, written by a shader  7  dispatches and draws of size 0
 *
 *   A direct draw in the lower right corner is in every picture. */
#include <stdbool.h>
#include "vkutil.h"
static const uint32_t vs[] =
#include "ind.vert.h"
   ;
static const uint32_t fs[] =
#include "ind.frag.h"
   ;
static const uint32_t copy_cs[] =
#include "ind.comp.h"
   ;
static const uint32_t count_cs[] =
#include "count.comp.h"
   ;

#define S 256

static VkPipeline
compute(struct vk *v, VkPipelineLayout l, const uint32_t *code, size_t size)
{
   VkComputePipelineCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = vk_shader(v, code, size),
                .pName = "main"},
      .layout = l};
   VkPipeline p;
   VK(vkCreateComputePipelines(v->dev, VK_NULL_HANDLE, 1, &ci, NULL, &p));
   return p;
}

static void
barrier(VkCommandBuffer cmd)
{
   VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                         .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                         .dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                                          VK_ACCESS_SHADER_READ_BIT |
                                          VK_ACCESS_SHADER_WRITE_BIT |
                                          VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT |
                           VK_PIPELINE_STAGE_HOST_BIT,
                        0, 1, &mb, 0, NULL, 0, NULL);
}

int
main(int argc, char **argv)
{
   if (argc < 2)
      return fprintf(stderr, "usage: see vkindirect.c\n"), 1;
   const int test = atoi(argv[1]);
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   const VkBufferUsageFlags usage =
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
      VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   struct buf args = vk_buffer(&v, 4096, usage);
   struct buf args2 = vk_buffer(&v, 4096, usage);
   struct buf counter = vk_buffer(&v, 4096, usage);
   struct buf cells = vk_buffer(&v, 4096, usage);
   struct buf indices = vk_buffer(&v, 4096, usage);
   struct buf out = vk_buffer(&v, S * S * 4, usage);
   memset(args.map, 0, 4096);
   memset(args2.map, 0xff, 4096);
   memset(counter.map, 0, 4096);
   for (unsigned i = 0; i < 256; i++) {
      ((float *)cells.map)[2 * i] = -1.0f + (i % 16) * 0.125f;
      ((float *)cells.map)[2 * i + 1] = -1.0f + (i / 16) * 0.125f;
   }
   for (unsigned i = 0; i < 2048; i++)
      ((uint16_t *)indices.map)[i] = i % 97;

   const bool indexed = test == 4 || test == 6;
   const bool copy = test == 1 || test == 6;
   const uint32_t draws = test == 5 ? 4 : test == 7 ? 3 : 1;
   static const uint32_t dispatch[8][3] = {
      {5, 3, 2}, {7, 2, 3}, {1, 1, 1}, {1, 1, 1},
      {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {0, 3, 2}};
   static const uint32_t draw[8][16] = {
      [0] = {3, 1, 0, 0}, [1] = {3, 1, 0, 0}, [2] = {3, 1, 0, 0},
      [3] = {3, 40, 7, 9},
      [4] = {9, 100, 6, 11, 20}, [6] = {9, 100, 6, 11, 20},
      [5] = {3, 5, 0, 0, /**/ 3, 5, 1, 32, /**/ 6, 3, 2, 64, /**/ 3, 16, 5, 96},
      [7] = {0, 5, 0, 0, /**/ 3, 0, 1, 32, /**/ 3, 7, 2, 64}};
   memcpy(args.map, dispatch[test], 12);
   for (unsigned d = 0; d < 4 && !indexed; d++)
      memcpy((char *)args.map + 16 + 32 * d, &draw[test][4 * d], 16);
   if (indexed)
      memcpy((char *)args.map + 16, draw[test], 20);
   const VkBuffer from = copy ? args2.buf : args.buf;

   VkDescriptorSetLayoutBinding bind[2] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo slci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 2,
      .pBindings = bind};
   VkDescriptorSetLayout sl[2];
   VK(vkCreateDescriptorSetLayout(v.dev, &slci, NULL, &sl[0]));
   sl[1] = sl[0];
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = sl};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4};
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 2,
      .poolSizeCount = 1,
      .pPoolSizes = &size};
   VkDescriptorPool dp;
   VK(vkCreateDescriptorPool(v.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dp,
      .descriptorSetCount = 2,
      .pSetLayouts = sl};
   VkDescriptorSet sets[2];
   VK(vkAllocateDescriptorSets(v.dev, &dsai, sets));
   VkDescriptorBufferInfo bi[4] = {{args.buf, 0, 4096}, {args2.buf, 0, 4096},
                                   {counter.buf, 0, 4096}, {args2.buf, 0, 4096}};
   for (unsigned i = 0; i < 2; i++) {
      VkWriteDescriptorSet w = {
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = sets[i],
         .descriptorCount = 2,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .pBufferInfo = &bi[2 * i]};
      vkUpdateDescriptorSets(v.dev, 1, &w, 0, NULL);
   }

   /* The picture */
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .extent = {S, S, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
               VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   VkImage img;
   VK(vkCreateImage(v.dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v.dev, img, &req);
   VK(vkBindImageMemory(v.dev, img, vk_alloc(&v, req, 0), 0));
   VkImageViewCreateInfo ivci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = ici.format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   VkImageView view;
   VK(vkCreateImageView(v.dev, &ivci, NULL, &view));
   VkAttachmentDescription att = {.format = ici.format,
                                  .samples = VK_SAMPLE_COUNT_1_BIT,
                                  .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                  .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                  .finalLayout =
                                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
   VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription sub = {.colorAttachmentCount = 1,
                               .pColorAttachments = &ref};
   VkSubpassDependency dep = {
      .srcSubpass = 0,
      .dstSubpass = VK_SUBPASS_EXTERNAL,
      .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
      .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass pass;
   VK(vkCreateRenderPass(v.dev, &rpci, NULL, &pass));
   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = pass,
      .attachmentCount = 1,
      .pAttachments = &view,
      .width = S,
      .height = S,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v.dev, &fbci, NULL, &fb));

   VkPipelineShaderStageCreateInfo stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_VERTEX_BIT,
       .module = vk_shader(&v, vs, sizeof vs),
       .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
       .module = vk_shader(&v, fs, sizeof fs),
       .pName = "main"}};
   VkVertexInputBindingDescription vb = {0, 8, VK_VERTEX_INPUT_RATE_INSTANCE};
   VkVertexInputAttributeDescription va = {0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
      .vertexBindingDescriptionCount = 1,
      .pVertexBindingDescriptions = &vb,
      .vertexAttributeDescriptionCount = 1,
      .pVertexAttributeDescriptions = &va};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport vp = {0, 0, S, S, 0, 1};
   VkRect2D sc = {{0, 0}, {S, S}};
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
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineColorBlendAttachmentState cba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cba};
   VkGraphicsPipelineCreateInfo gp = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vps,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pColorBlendState = &cb,
      .layout = pl,
      .renderPass = pass};
   VkPipeline graphics;
   VK(vkCreateGraphicsPipelines(v.dev, VK_NULL_HANDLE, 1, &gp, NULL, &graphics));

   VkCommandBuffer cmd = vk_begin(&v);
   if (copy) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                        compute(&v, pl, copy_cs, sizeof copy_cs));
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1,
                              &sets[0], 0, NULL);
      vkCmdDispatch(cmd, 64, 1, 1);
      barrier(cmd);
   }
   if (test < 2 || test == 7) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                        compute(&v, pl, count_cs, sizeof count_cs));
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1,
                              &sets[1], 0, NULL);
      vkCmdDispatchIndirect(cmd, from, 0);
      barrier(cmd);
   }
   if (test >= 2) {
      VkClearValue clear = {.color = {.float32 = {0.1f, 0.2f, 0.3f, 1}}};
      VkRenderPassBeginInfo rp = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
         .renderPass = pass,
         .framebuffer = fb,
         .renderArea = sc,
         .clearValueCount = 1,
         .pClearValues = &clear};
      VkDeviceSize zero = 0;
      vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphics);
      vkCmdBindVertexBuffers(cmd, 0, 1, &cells.buf, &zero);
      vkCmdBindIndexBuffer(cmd, indices.buf, 0, VK_INDEX_TYPE_UINT16);
      if (indexed)
         vkCmdDrawIndexedIndirect(cmd, from, 16, 1, 20);
      else
         vkCmdDrawIndirect(cmd, from, 16, draws, 32);
      vkCmdDraw(cmd, 3, 1, 0, 255);
      vkCmdEndRenderPass(cmd);
      VkBufferImageCopy r = {
         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .imageExtent = {S, S, 1}};
      vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             out.buf, 1, &r);
   }
   vk_run(&v, cmd);

   bool bad = false;
   if (test < 2 || test == 7) {
      const uint32_t *n = counter.map, *d = dispatch[test];
      const uint32_t groups = d[0] * d[1] * d[2];
      const uint32_t want[4] = {
         groups * 8, groups ? d[0] * 10000 + d[1] * 100 + d[2] : 0,
         groups ? d[0] * 4 - 1 : 0, groups ? d[1] * 2 - 1 : 0};
      for (unsigned i = 0; i < 4; i++) {
         if (n[i] != want[i]) {
            printf("counter %u = %u, expected %u\n", i, n[i], want[i]);
            bad = true;
         }
      }
   }
   if (argc > 2) {
      FILE *f = fopen(argv[2], "wb");
      const uint8_t *p = out.map;
      fprintf(f, "P6\n%d %d\n255\n", S, S);
      for (unsigned i = 0; i < S * S; i++)
         fwrite(p + 4 * i, 3, 1, f);
      fclose(f);
   }
   printf("%s vkindirect %d\n", bad ? "FAIL" : "PASS", test);
   return bad;
}
