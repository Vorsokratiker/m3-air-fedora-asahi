/* What a render pass costs: N passes one after the other, each loads and
 * stores its target and clears a small square with a draw, by size of the
 * target. And N dispatches of vkCmdFillBuffer. A barrier follows each.
 * Usage: [GENERAL=1] vkpass [passes [rounds]] */
#include "vkutil.h"
#include <time.h>

static int general; /* the driver merges passes with the other layouts */

static double
ms(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void
barrier(VkCommandBuffer cmd)
{
   VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                         .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                         .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT |
                                          VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL,
                        0, NULL);
}

static void
test(struct vk *v, bool depth, unsigned w, unsigned h, int passes, int rounds)
{
   const VkImageAspectFlags aspect =
      depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = depth ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM,
      .extent = {w, h, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .usage = depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                     : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
   VkImage img;
   VK(vkCreateImage(v->dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, img, &req);
   VkDeviceMemory mem = vk_alloc(v, req, 0);
   VK(vkBindImageMemory(v->dev, img, mem, 0));
   VkImageViewCreateInfo vci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = ici.format,
      .subresourceRange = {aspect, 0, 1, 0, 1}};
   VkImageView view;
   VK(vkCreateImageView(v->dev, &vci, NULL, &view));

   VkRenderPass rp[2];
   VkFramebuffer fb[2];
   for (int i = 0; i < 2; i++) {
      VkAttachmentDescription at = {
         .format = ici.format,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = i ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout =
            i ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
      VkAttachmentReference ref = {0, general ? VK_IMAGE_LAYOUT_GENERAL
                                   : depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                           : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
      VkSubpassDescription sub = {.colorAttachmentCount = !depth,
                                  .pColorAttachments = &ref,
                                  .pDepthStencilAttachment =
                                     depth ? &ref : NULL};
      VkRenderPassCreateInfo rpci = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
         .attachmentCount = 1,
         .pAttachments = &at,
         .subpassCount = 1,
         .pSubpasses = &sub};
      VK(vkCreateRenderPass(v->dev, &rpci, NULL, &rp[i]));
      VkFramebufferCreateInfo fbci = {
         .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
         .renderPass = rp[i],
         .attachmentCount = 1,
         .pAttachments = &view,
         .width = w,
         .height = h,
         .layers = 1};
      VK(vkCreateFramebuffer(v->dev, &fbci, NULL, &fb[i]));
   }

   double best = 1e9;
   for (int r = 0; r < rounds; r++) {
      VkCommandBuffer cmd = vk_begin(v);
      for (int p = 0; p < passes; p++) {
         const int load = r || p;
         VkClearValue clear = {0};
         VkRenderPassBeginInfo bi = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = rp[load],
            .framebuffer = fb[load],
            .renderArea = {{0, 0}, {w, h}},
            .clearValueCount = 1,
            .pClearValues = &clear};
         vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
         VkClearAttachment ca = {.aspectMask = aspect};
         VkClearRect rect = {{{0, 0}, {2, 2}}, 0, 1};
         vkCmdClearAttachments(cmd, 1, &ca, 1, &rect);
         vkCmdEndRenderPass(cmd);
         barrier(cmd);
      }
      const double t = ms();
      vk_run(v, cmd);
      const double d = ms() - t;
      if (r && d < best)
         best = d;
   }
   printf("%-6s %5ux%-5u %7.3f ms per pass\n", depth ? "depth" : "colour", w,
          h, best / passes);
   fflush(stdout);
   for (int i = 0; i < 2; i++) {
      vkDestroyFramebuffer(v->dev, fb[i], NULL);
      vkDestroyRenderPass(v->dev, rp[i], NULL);
   }
   vkDestroyImageView(v->dev, view, NULL);
   vkDestroyImage(v->dev, img, NULL);
   vkFreeMemory(v->dev, mem, NULL);
}

int
main(int argc, char **argv)
{
   const int passes = argc > 1 ? atoi(argv[1]) : 20;
   const int rounds = argc > 2 ? atoi(argv[2]) : 5;
   general = getenv("GENERAL") != NULL;
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   struct buf b = vk_buffer(&v, 4096, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   double best = 1e9;
   for (int r = 0; r < rounds; r++) {
      VkCommandBuffer cmd = vk_begin(&v);
      for (int p = 0; p < passes; p++) {
         vkCmdFillBuffer(cmd, b.buf, 0, 4096, p);
         barrier(cmd);
      }
      const double t = ms();
      vk_run(&v, cmd);
      const double d = ms() - t;
      if (r && d < best)
         best = d;
   }
   printf("compute (4 KiB fill) %6.3f ms per job\n", best / passes);
   vk_buffer_free(&v, &b);

   static const unsigned size[][2] = {
      {16, 16}, {256, 256}, {1920, 1080}, {4096, 4096}, {8192, 8192}};
   for (int d = 0; d < 2; d++)
      for (unsigned i = 0; i < 5; i++)
         test(&v, d, size[i][0], size[i][1], passes, rounds);
   vk_close(&v);
   return 0;
}
