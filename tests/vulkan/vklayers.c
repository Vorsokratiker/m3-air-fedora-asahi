/* A render with several layers (multiview), colour, D32 and S8, and enough
 * triangles that the firmware renders in parts: it then stores and reloads all
 * layers itself. Every layer is checked against the same draws on the CPU.
 *
 *   vklayers [-1] VIEWS INSTANCES        131072 triangles per view and instance
 *     -1  layers start at 1 of the images instead of 0
 */
#include <stdbool.h>
#include <unistd.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "layers.vert.h"
   ;
static const uint32_t fs[] =
#include "layers.frag.h"
   ;
#define N 512
#define CELLS (256 * 256)

int
main(int argc, char **argv)
{
   unsigned first = argc > 1 && !strcmp(argv[1], "-1");
   argv += first, argc -= first;
   if (argc != 3)
      return fprintf(stderr, "usage: vklayers [-1] VIEWS INSTANCES\n"), 1;
   const unsigned views = atoi(argv[1]), instances = atoi(argv[2]);

   const char *iext[] = {"VK_KHR_get_physical_device_properties2"};
   const char *dext[] = {"VK_KHR_multiview"};
   VkPhysicalDeviceMultiviewFeatures mv = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES,
      .multiview = true};
   struct vk v;
   vk_device_next = &mv;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT, iext, 1, dext, 1);

   static const VkFormat formats[2] = {
      VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_D32_SFLOAT_S8_UINT};
   VkImage img[2];
   VkImageView view[2];
   VkAttachmentDescription att[2];
   for (unsigned i = 0; i < 2; i++) {
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = formats[i],
         .extent = {N, N, 1},
         .mipLevels = 1,
         .arrayLayers = first + views,
         .samples = 1,
         .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                  (i ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                     : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)};
      VK(vkCreateImage(v.dev, &ici, NULL, &img[i]));
      VkMemoryRequirements req;
      vkGetImageMemoryRequirements(v.dev, img[i], &req);
      VK(vkBindImageMemory(v.dev, img[i], vk_alloc(&v, req, 0), 0));
      VkImageViewCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
         .image = img[i],
         .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
         .format = formats[i],
         .subresourceRange = {i ? VK_IMAGE_ASPECT_DEPTH_BIT |
                                     VK_IMAGE_ASPECT_STENCIL_BIT
                                : VK_IMAGE_ASPECT_COLOR_BIT,
                              0, 1, first, views}};
      VK(vkCreateImageView(v.dev, &ci, NULL, &view[i]));
      att[i] = (VkAttachmentDescription){
         .format = formats[i],
         .samples = 1,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE,
         .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   }
   VkAttachmentReference cref = {0, VK_IMAGE_LAYOUT_GENERAL},
                         zref = {1, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription sub = {.colorAttachmentCount = 1,
                               .pColorAttachments = &cref,
                               .pDepthStencilAttachment = &zref};
   const uint32_t mask = (1u << views) - 1;
   VkRenderPassMultiviewCreateInfo rmv = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO,
      .subpassCount = 1,
      .pViewMasks = &mask};
   VkSubpassDependency dep = {
      0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
      VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
      VK_ACCESS_TRANSFER_READ_BIT};
   VkRenderPassCreateInfo rci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .pNext = &rmv,
      .attachmentCount = 2,
      .pAttachments = att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass pass;
   VK(vkCreateRenderPass(v.dev, &rci, NULL, &pass));
   VkFramebufferCreateInfo fci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = pass,
      .attachmentCount = 2,
      .pAttachments = view,
      .width = N,
      .height = N,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v.dev, &fci, NULL, &fb));

   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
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
      .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = 1};
   VkPipelineColorBlendAttachmentState cb = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cb};
   /* The stencil counts how often a pixel came closer. */
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = true,
      .depthWriteEnable = true,
      .depthCompareOp = VK_COMPARE_OP_LESS,
      .stencilTestEnable = true,
      .front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_INCREMENT_AND_CLAMP,
                VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xff, 0xff, 0}};
   ds.back = ds.front;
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
   VK(vkCreateGraphicsPipelines(v.dev, 0, 1, &gci, NULL, &pipe));

   const size_t px = (size_t)N * N * views;
   struct buf out[3];
   for (unsigned i = 0; i < 3; i++)
      out[i] = vk_buffer(&v, px * (i == 2 ? 1 : 4),
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   VkCommandBuffer cmd = vk_begin(&v);
   VkClearValue clear[2] = {{{{1, 1, 1, 1}}}};
   clear[1].depthStencil = (VkClearDepthStencilValue){1, 3};
   VkRenderPassBeginInfo rbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = pass,
      .framebuffer = fb,
      .renderArea = sc,
      .clearValueCount = 2,
      .pClearValues = clear};
   vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDraw(cmd, CELLS * 6, instances, 0, 0);
   vkCmdEndRenderPass(cmd);
   static const VkImageAspectFlags aspect[3] = {VK_IMAGE_ASPECT_COLOR_BIT,
                                                VK_IMAGE_ASPECT_DEPTH_BIT,
                                                VK_IMAGE_ASPECT_STENCIL_BIT};
   for (unsigned i = 0; i < 3; i++) {
      VkBufferImageCopy r = {.imageSubresource = {aspect[i], 0, first, views},
                             .imageExtent = {N, N, 1}};
      vkCmdCopyImageToBuffer(cmd, img[i > 0], VK_IMAGE_LAYOUT_GENERAL,
                             out[i].buf, 1, &r);
   }
   vk_run(&v, cmd);

   int failed = 0;
   for (unsigned w = 0; w < views; w++) {
      unsigned bad[3] = {0};
      for (unsigned p = 0; p < N * N; p++) {
         const uint32_t cell = p / N / 2 * 256 + p % N / 2;
         uint32_t best = 256, count = 3, color = 0xffffffff;
         for (uint32_t i = 0; i < instances; i++) {
            uint32_t z = (cell * 7 + i * 5 + w * 3 + 1) * 2654435761u >> 13 & 255;
            if (z < best) {
               best = z;
               count++;
               color = 0xff000000 | z << 16 | w << 8 | i;
            }
         }
         const size_t at = (size_t)w * N * N + p;
         bad[0] += ((uint32_t *)out[0].map)[at] != color;
         bad[1] += ((float *)out[1].map)[at] != best / 256.f;
         bad[2] += ((uint8_t *)out[2].map)[at] != count;
      }
      printf("layer %u: wrong pixels: colour %u, depth %u, stencil %u\n",
             first + w, bad[0], bad[1], bad[2]);
      failed |= bad[0] || bad[1] || bad[2];
   }
   printf("%s vklayers\n", failed ? "FAIL" : "PASS");
   return failed;
}
