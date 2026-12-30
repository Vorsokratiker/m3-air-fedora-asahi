/* What geometry costs by amount: one depth pass with N small triangles, from
 * 50 thousand to 2 million, by size of the target. The time per triangle
 * jumps where the parameter buffer of the kernel is full and the GPU renders
 * in parts (partial_renders in debugfs asahi/g15_accounting).
 * Usage: vkgeom [WIDTH [MAX_THOUSAND_TRIANGLES [PIXELS]]], PIXELS: size of a
 * triangle. Run as root it also prints the partial renders per pass. */
#include "vkutil.h"
#include <time.h>

static const uint32_t geom_vert[] =
#include "geom.vert.h"
   ;

static double
ms(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static long
partials(void)
{
   char line[4096];
   long n = -1;
   FILE *f = fopen("/sys/kernel/debug/asahi/g15_accounting", "r");
   while (f && fgets(line, sizeof(line), f)) {
      char *p = strstr(line, " partials=");
      if (p)
         n = atol(p + 10);
   }
   if (f)
      fclose(f);
   return n;
}

int
main(int argc, char **argv)
{
   const unsigned w = argc > 1 ? atoi(argv[1]) : 8192;
   const unsigned max = argc > 2 ? atoi(argv[2]) : 1000;
   const float size = (argc > 3 ? atof(argv[3]) : 1.5) * 2 / w;
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_D32_SFLOAT,
                            .extent = {w, w, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
   VkImage img;
   VK(vkCreateImage(v.dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v.dev, img, &req);
   VkDeviceMemory mem = vk_alloc(&v, req, 0);
   VK(vkBindImageMemory(v.dev, img, mem, 0));
   VkImageViewCreateInfo vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = ici.format,
                                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
   VkImageView view;
   VK(vkCreateImageView(v.dev, &vci, NULL, &view));
   VkAttachmentDescription at = {.format = ici.format,
                                 .samples = VK_SAMPLE_COUNT_1_BIT,
                                 .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                 .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                 .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                 .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                 .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription sub = {.pDepthStencilAttachment = &ref};
   VkRenderPassCreateInfo rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                  .attachmentCount = 1,
                                  .pAttachments = &at,
                                  .subpassCount = 1,
                                  .pSubpasses = &sub};
   VkRenderPass rp;
   VK(vkCreateRenderPass(v.dev, &rpci, NULL, &rp));
   VkFramebufferCreateInfo fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                   .renderPass = rp,
                                   .attachmentCount = 1,
                                   .pAttachments = &view,
                                   .width = w,
                                   .height = w,
                                   .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v.dev, &fbci, NULL, &fb));

   VkPipelineLayoutCreateInfo lci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &(VkPushConstantRange){VK_SHADER_STAGE_VERTEX_BIT, 0, 4}};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v.dev, &lci, NULL, &layout));
   VkPipelineShaderStageCreateInfo stage = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .module = vk_shader(&v, geom_vert, sizeof(geom_vert)),
      .pName = "main"};
   VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport vp = {0, 0, w, w, 0, 1};
   VkRect2D sc = {{0, 0}, {w, w}};
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo mss = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = 1, .depthWriteEnable = 1, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
   VkGraphicsPipelineCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 1, .pStages = &stage, .pVertexInputState = &vi,
      .pInputAssemblyState = &ia, .pViewportState = &vps,
      .pRasterizationState = &rs, .pMultisampleState = &mss,
      .pDepthStencilState = &ds, .layout = layout, .renderPass = rp};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v.dev, NULL, 1, &pci, NULL, &pipe));

   for (unsigned k = 25; k <= max; k = k < 100 ? k * 2 : k + 100) {
      double best = 1e9;
      const long before = partials();
      for (int r = 0; r < 4; r++) {
         VkCommandBuffer cmd = vk_begin(&v);
         VkClearValue clear = {.depthStencil = {1, 0}};
         VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                     .renderPass = rp, .framebuffer = fb,
                                     .renderArea = sc, .clearValueCount = 1,
                                     .pClearValues = &clear};
         vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
         vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
         vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 4, &size);
         for (unsigned d = 0; d < k; d += 25)
            vkCmdDraw(cmd, 25000 * 3, 1, d * 3000, 0);
         vkCmdEndRenderPass(cmd);
         const double t = ms();
         vk_run(&v, cmd);
         const double e = ms() - t;
         if (r && e < best)
            best = e;
      }
      printf("%ux%u %5u k triangles %8.3f ms %7.2f ns each, %.1f partial renders\n",
             w, w, k, best, best * 1e3 / k, (partials() - before) / 4.0);
      fflush(stdout);
   }
   return 0;
}
