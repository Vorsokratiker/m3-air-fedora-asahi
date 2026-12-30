/* Stores in vertex and fragment shaders, against the rules: what is hidden,
 * discarded later or fails late tests still stores, helper invocations and
 * what fails early tests do not.
 *
 *   vkstores [NAME...]        all cases without names
 */
#include <stdbool.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "stores.vert.h"
   ;
static const uint32_t fs[] =
#include "stores.frag.h"
   ;
static const uint32_t early_fs[] =
#include "storese.frag.h"
   ;
#define N 64

static const struct {
   const char *name;
   int mode;
   bool early, depth, backwards, discard, alone; /* discard: no rasterization */
   VkCompareOp op;
   unsigned count[2]; /* stores per even and odd pixel */
   unsigned color[2]; /* instance + 1, 0 = cleared */
} tests[] = {
   {"vertex", 9, .count = {0, 0}, .color = {3, 3}},
   {"vertex-discard", 9, .discard = true},
   {"store", 0, .count = {1, 1}, .color = {3, 3}},
   {"count", 1, .count = {3, 3}, .color = {3, 3}},
   {"discard-first", 2, .count = {3, 0}, .color = {3, 0}},
   {"discard-after", 3, .count = {3, 3}, .color = {3, 0}},
   {"image", 4, .count = {1, 1}, .color = {3, 3}},
   {"image-count", 5, .count = {3, 3}, .color = {3, 3}},
#define D .depth = true, .op = VK_COMPARE_OP_LESS
   {"late", 1, D, .count = {3, 3}, .color = {1, 1}},
   {"late-backwards", 1, D, .backwards = true, .count = {3, 3}, .color = {3, 3}},
   {"late-discard", 2, D, .count = {3, 0}, .color = {1, 0}},
   {"late-discard-after", 3, D, .count = {3, 3}, .color = {1, 0}},
   {"late-never", 1, .depth = true, .op = VK_COMPARE_OP_NEVER, .count = {3, 3}},
   {"early", 1, true, D, .count = {1, 1}, .color = {1, 1}},
   {"early-backwards", 1, true, D, .backwards = true, .count = {3, 3},
    .color = {3, 3}},
   {"count-alone", 1, .alone = true, .count = {3, 3}},
   {"vertex-alone", 9, .alone = true},
   {"early-never", 1, true, .depth = true, .op = VK_COMPARE_OP_NEVER},
};

static VkImage
image(struct vk *v, VkFormat f, VkImageUsageFlags usage,
      VkImageAspectFlags aspect, VkImageView *view)
{
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = f,
                            .extent = {N, N, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = 1,
                            .usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT};
   VkImage img;
   VK(vkCreateImage(v->dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, img, &req);
   VK(vkBindImageMemory(v->dev, img, vk_alloc(v, req, 0), 0));
   VkImageViewCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = f,
      .subresourceRange = {aspect, 0, 1, 0, 1}};
   VK(vkCreateImageView(v->dev, &ci, NULL, view));
   return img;
}

static bool
run(struct vk *v, unsigned t)
{
   const bool depth = tests[t].depth;
   VkImageView view[2], store_view;
   VkImage color = image(v, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT, &view[0]);
   VkImage zimg = image(
         v, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
         VK_IMAGE_ASPECT_DEPTH_BIT, &view[1]);
   VkImage store = image(v, VK_FORMAT_R32_UINT, VK_IMAGE_USAGE_STORAGE_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT, &store_view);
   VkAttachmentDescription att[2] = {
      {.format = VK_FORMAT_R8G8B8A8_UNORM,
       .samples = 1,
       .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
       .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
       .finalLayout = VK_IMAGE_LAYOUT_GENERAL},
      {.format = VK_FORMAT_D32_SFLOAT,
       .samples = 1,
       .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
       .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
       .finalLayout = VK_IMAGE_LAYOUT_GENERAL}};
   VkAttachmentReference cref = {0, VK_IMAGE_LAYOUT_GENERAL},
                         zref = {1, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription sub = {.colorAttachmentCount = 1,
                               .pColorAttachments = &cref,
                               .pDepthStencilAttachment = depth ? &zref : NULL};
   VkSubpassDependency dep = {
      0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
      VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT};
   VkRenderPassCreateInfo rci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1 + depth,
      .pAttachments = att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass pass;
   VK(vkCreateRenderPass(v->dev, &rci, NULL, &pass));
   VkFramebufferCreateInfo fci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = pass,
      .attachmentCount = 1 + depth,
      .pAttachments = view,
      .width = N,
      .height = N,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v->dev, &fci, NULL, &fb));

   const VkShaderStageFlags both =
      VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
   VkDescriptorSetLayoutBinding b[3] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both},
      {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, both}};
   VkDescriptorSetLayoutCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 3,
      .pBindings = b};
   VkDescriptorSetLayout dl;
   VK(vkCreateDescriptorSetLayout(v->dev, &dci, NULL, &dl));
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &dl};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v->dev, &lci, NULL, &layout));
   VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
   VkDescriptorPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = sizes};
   VkDescriptorPool pool;
   VK(vkCreateDescriptorPool(v->dev, &pci, NULL, &pool));
   VkDescriptorSetAllocateInfo sai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &dl};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(v->dev, &sai, &set));

   struct buf count = vk_buffer(v, N * N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct buf seen = vk_buffer(v, 64 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct buf out[3];
   for (unsigned i = 0; i < 3; i++)
      out[i] = vk_buffer(v, N * N * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   memset(count.map, 0, N * N * 4);
   memset(seen.map, 0, 64 * 4);
   VkDescriptorBufferInfo bi[2] = {{count.buf, 0, VK_WHOLE_SIZE},
                                   {seen.buf, 0, VK_WHOLE_SIZE}};
   VkDescriptorImageInfo ii = {0, store_view, VK_IMAGE_LAYOUT_GENERAL};
   VkWriteDescriptorSet w[3];
   for (unsigned i = 0; i < 3; i++) {
      w[i] = (VkWriteDescriptorSet){
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = i,
         .descriptorCount = 1,
         .descriptorType = b[i].descriptorType,
         .pBufferInfo = i < 2 ? &bi[i] : NULL,
         .pImageInfo = &ii};
   }
   vkUpdateDescriptorSets(v->dev, 3, w, 0, NULL);

   const uint32_t spec[2] = {tests[t].mode, tests[t].backwards};
   VkSpecializationMapEntry me[2] = {{0, 0, 4}, {1, 4, 4}};
   VkSpecializationInfo si = {2, me, 8, spec};
   VkPipelineShaderStageCreateInfo st[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_VERTEX_BIT, vk_shader(v, vs, sizeof vs), "main", &si},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_FRAGMENT_BIT,
       tests[t].early ? vk_shader(v, early_fs, sizeof early_fs)
                      : vk_shader(v, fs, sizeof fs),
       "main", &si}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport vp = {0, 0, N, N, 0, 1};
   VkRect2D sc = {{0, 0}, {N, N}};
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &vp,
      .scissorCount = 1,
      .pScissors = &sc};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .rasterizerDiscardEnable = tests[t].discard,
      .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = 1};
   VkPipelineColorBlendAttachmentState cb = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cb};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = depth,
      .depthWriteEnable = depth,
      .depthCompareOp = tests[t].op};
   VkGraphicsPipelineCreateInfo gci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = st,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vps,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pDepthStencilState = &ds,
      .pColorBlendState = &bs,
      .layout = layout,
      .renderPass = pass};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v->dev, 0, 1, &gci, NULL, &pipe));

   VkCommandBuffer cmd = vk_begin(v);
   VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   VkImageMemoryBarrier ib = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                              .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                              .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                              .image = store,
                              .subresourceRange = all};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &ib);
   VkClearColorValue zero = {0};
   vkCmdClearColorImage(cmd, store, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
   ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
   ib.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, 0, 0, NULL, 0, NULL,
                        1, &ib);
   VkClearValue clear[2] = {{{{0, 0, 0, 0}}}};
   clear[1].depthStencil = (VkClearDepthStencilValue){1, 0};
   VkRenderPassBeginInfo rbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = pass,
      .framebuffer = fb,
      .renderArea = sc,
      .clearValueCount = 1 + depth,
      .pClearValues = clear};
   vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                           &set, 0, NULL);
   vkCmdDraw(cmd, 6, 3, 0, 0);
   vkCmdEndRenderPass(cmd);
   VkBufferImageCopy r = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                          .imageExtent = {N, N, 1}};
   /* On its own, the render has to make its stores visible to the CPU. */
   if (tests[t].alone) {
      vk_run(v, cmd);
      unsigned missing = 0;
      for (unsigned p = 0; p < N * N; p++)
         missing += ((uint32_t *)count.map)[p] != tests[t].count[0];
      for (unsigned i = 0; i < 18; i++)
         missing += ((uint32_t *)seen.map)[i] !=
                    (tests[t].mode == 9 ? 1000 + i : 0);
      printf("%s %s: %u missing\n", missing ? "FAIL" : "PASS", tests[t].name,
             missing);
      return !missing;
   }
   vkCmdCopyImageToBuffer(cmd, color, VK_IMAGE_LAYOUT_GENERAL, out[0].buf, 1, &r);
   vkCmdCopyImageToBuffer(cmd, store, VK_IMAGE_LAYOUT_GENERAL, out[1].buf, 1, &r);
   if (depth) {
      r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
      vkCmdCopyImageToBuffer(cmd, zimg, VK_IMAGE_LAYOUT_GENERAL, out[2].buf, 1,
                             &r);
   }
   vk_run(v, cmd);

   const bool vertex = tests[t].mode == 9;
   const bool in_image = tests[t].mode == 4 || tests[t].mode == 5;
   const bool value = tests[t].mode == 0 || tests[t].mode == 4;
   const uint32_t *got = in_image ? out[1].map : count.map;
   unsigned bad[4] = {0}, first[2] = {0};
   float first_z = 0;
   for (unsigned i = 0; i < 18; i++)
      bad[0] += ((uint32_t *)seen.map)[i] != (vertex ? 1000 + i : 0);
   for (unsigned p = 0; p < N * N; p++) {
      const unsigned odd = (p ^ p / N) & 1;
      const uint32_t c = tests[t].count[odd];
      const uint32_t want = value ? 0x10000 | p / N << 8 | p % N : c;
      const uint32_t k = tests[t].color[odd];
      if (got[p] != want && !bad[1]++)
         first[0] = got[p];
      if (((uint32_t *)out[0].map)[p] != (k ? 0xffff0000 | k : 0) && !bad[2]++)
         first[1] = ((uint32_t *)out[0].map)[p];
      /* The instance that is seen also left its depth. */
      const unsigned i = tests[t].backwards ? 3 - k : k - 1;
      const float z = ((float *)out[2].map)[p];
      if (depth && z != (k ? 0.25f + 0.125f * i : 1) && !bad[3]++)
         first_z = z;
   }
   const bool ok = !bad[0] && !bad[1] && !bad[2] && !bad[3];
   printf("%s %s", ok ? "PASS" : "FAIL", tests[t].name);
   if (!ok)
      printf(": wrong: vertices %u, stores %u (first %#x), colours %u (first "
             "%#x), depth %u (first %g)",
             bad[0], bad[1], first[0], bad[2], first[1], bad[3], first_z);
   printf("\n");
   return ok;
}

int
main(int argc, char **argv)
{
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);
   int failed = 0, ran = 0;
   for (unsigned t = 0; t < sizeof tests / sizeof *tests; t++) {
      bool on = argc < 2;
      for (int i = 1; i < argc; i++)
         on |= !strcmp(argv[i], tests[t].name);
      if (on) {
         ran++;
         failed |= !run(&v, t);
         fflush(stdout);
      }
   }
   return failed || !ran;
}
