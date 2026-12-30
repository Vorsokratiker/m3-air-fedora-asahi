/* A colour target and a depth buffer of different sizes. The render area is
 * what both have, and everything outside of it must stay as it was.
 *
 *   vksize CW CH DW DH [clear]   clear: the render clears both */
#include <stdbool.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "size.vert.h"
   ;
static const uint32_t fs[] =
#include "size.frag.h"
   ;

struct image {
   VkImage image;
   VkImageView view;
   struct buf out;
};

static struct image
make(struct vk *v, VkFormat format, VkImageAspectFlags aspect, unsigned w,
     unsigned h, VkImageUsageFlags usage)
{
   struct image i;
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = format,
                            .extent = {w, h, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = 1,
                            .usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT};
   VK(vkCreateImage(v->dev, &ici, NULL, &i.image));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, i.image, &req);
   VK(vkBindImageMemory(v->dev, i.image, vk_alloc(v, req, 0), 0));
   VkImageViewCreateInfo vci = {.sType =
                                   VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = i.image,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = format,
                                .subresourceRange = {aspect, 0, 1, 0, 1}};
   VK(vkCreateImageView(v->dev, &vci, NULL, &i.view));
   i.out = vk_buffer(v, 4 * w * h, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   memset(i.out.map, 0xee, 4 * w * h);
   return i;
}

static void
barrier(VkCommandBuffer cmd)
{
   VkMemoryBarrier b = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL,
                        0, NULL);
}

int
main(int argc, char **argv)
{
   if (argc < 5) {
      fprintf(stderr, "vksize CW CH DW DH [clear]\n");
      return 2;
   }
   const unsigned cw = atoi(argv[1]), ch = atoi(argv[2]), dw = atoi(argv[3]),
                  dh = atoi(argv[4]);
   const bool clear = argc > 5;
   const unsigned w = cw < dw ? cw : dw, h = ch < dh ? ch : dh;

   VkPhysicalDeviceVulkan13Features f13 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
      .dynamicRendering = VK_TRUE};
   vk_device_next = &f13;
   vk_api = VK_API_VERSION_1_3;
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   struct image c = make(&v, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT,
                         cw, ch, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
   struct image d = make(&v, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, dw,
                         dh, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);

   VkPushConstantRange pr = {
      VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20};
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pr};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v.dev, &lci, NULL, &layout));
   VkPipelineShaderStageCreateInfo st[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_VERTEX_BIT, vk_shader(&v, vs, sizeof vs), "main"},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_FRAGMENT_BIT, vk_shader(&v, fs, sizeof fs), "main"}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport vp = {0, 0, w, h, 0, 1};
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &vp,
      .scissorCount = 1};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = 1};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = VK_TRUE,
      .depthWriteEnable = VK_TRUE,
      .depthCompareOp = VK_COMPARE_OP_LESS};
   VkPipelineColorBlendAttachmentState att = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &att};
   VkDynamicState dyn = VK_DYNAMIC_STATE_SCISSOR;
   VkPipelineDynamicStateCreateInfo dy = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 1,
      .pDynamicStates = &dyn};
   VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
   VkPipelineRenderingCreateInfo pri = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .colorAttachmentCount = 1,
      .pColorAttachmentFormats = &cf,
      .depthAttachmentFormat = VK_FORMAT_D32_SFLOAT};
   VkGraphicsPipelineCreateInfo gci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .pNext = &pri,
      .stageCount = 2,
      .pStages = st,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vps,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pDepthStencilState = &ds,
      .pColorBlendState = &cb,
      .pDynamicState = &dy,
      .layout = layout};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v.dev, 0, 1, &gci, NULL, &pipe));

   VkCommandBuffer cmd = vk_begin(&v);
   VkImageMemoryBarrier ib[2];
   for (unsigned i = 0; i < 2; i++)
      ib[i] = (VkImageMemoryBarrier){
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .image = i ? d.image : c.image,
         .subresourceRange = {i ? VK_IMAGE_ASPECT_DEPTH_BIT
                                : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                        2, ib);
   VkClearColorValue blue = {{0, 0, 1, 1}};
   VkClearDepthStencilValue half = {0.5f, 0};
   vkCmdClearColorImage(cmd, c.image, VK_IMAGE_LAYOUT_GENERAL, &blue, 1,
                        &ib[0].subresourceRange);
   vkCmdClearDepthStencilImage(cmd, d.image, VK_IMAGE_LAYOUT_GENERAL, &half, 1,
                               &ib[1].subresourceRange);
   barrier(cmd);

   const VkAttachmentLoadOp load =
      clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
   VkRenderingAttachmentInfo ca = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = c.view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
      .loadOp = load,
      .clearValue.color = {{1, 1, 1, 1}}};
   VkRenderingAttachmentInfo da = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = d.view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
      .loadOp = load,
      .clearValue.depthStencil = {0.625f, 0}};
   VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                         .renderArea = {{0, 0}, {w, h}},
                         .layerCount = 1,
                         .colorAttachmentCount = 1,
                         .pColorAttachments = &ca,
                         .pDepthAttachment = &da};
   vkCmdBeginRendering(cmd, &ri);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   /* Red passes in the left half, green fails everywhere. */
   VkRect2D left = {{0, 0}, {w / 2, h}}, all = {{0, 0}, {w, h}};
   const float red[5] = {1, 0, 0, 1, 0.25f}, green[5] = {0, 1, 0, 1, 0.75f};
   vkCmdSetScissor(cmd, 0, 1, &left);
   vkCmdPushConstants(cmd, layout, pr.stageFlags, 0, 20, red);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdSetScissor(cmd, 0, 1, &all);
   vkCmdPushConstants(cmd, layout, pr.stageFlags, 0, 20, green);
   vkCmdDraw(cmd, 3, 1, 0, 0);
   vkCmdEndRendering(cmd);
   barrier(cmd);

   VkBufferImageCopy bc = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           .imageExtent = {cw, ch, 1}};
   vkCmdCopyImageToBuffer(cmd, c.image, VK_IMAGE_LAYOUT_GENERAL, c.out.buf, 1,
                          &bc);
   bc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
   bc.imageExtent = (VkExtent3D){dw, dh, 1};
   vkCmdCopyImageToBuffer(cmd, d.image, VK_IMAGE_LAYOUT_GENERAL, d.out.buf, 1,
                          &bc);
   vk_run(&v, cmd);

   unsigned bad = 0;
   for (unsigned i = 0; i < 2; i++) {
      const unsigned iw = i ? dw : cw, ih = i ? dh : ch;
      for (unsigned y = 0; y < ih; y++) {
         for (unsigned x = 0; x < iw; x++) {
            const bool in = x < w && y < h, hit = in && x < w / 2;
            uint32_t want, got = ((uint32_t *)(i ? d : c).out.map)[y * iw + x];
            const float z = hit ? 0.25f : in && clear ? 0.625f : 0.5f;
            memcpy(&want, &z, 4);
            if (!i)
               want = hit ? 0xff0000ff : in && clear ? 0xffffffff : 0xffff0000;
            if (got != want && bad++ < 8)
               printf("%s %u,%u: %08x, not %08x\n", i ? "depth" : "colour", x, y,
                      got, want);
         }
      }
   }
   printf("colour %ux%u depth %ux%u%s: %s (%u wrong)\n", cw, ch, dw, dh,
          clear ? " clear" : "", bad ? "FAIL" : "ok", bad);
   return bad != 0;
}
