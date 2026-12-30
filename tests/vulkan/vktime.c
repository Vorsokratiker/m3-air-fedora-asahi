/* Timestamps: around a fill of a large buffer, a render pass with a clear, an
 * empty render pass (loads, no draw) and nothing at all. They must be in
 * order, inside of the calibrated times before and after, and the copy that
 * the GPU makes must be the same. Usage: vktime [rounds [fill MB]]; the times
 * of the last round are printed. */
#include "vkutil.h"

#define DIM    256
#define STAMPS 7

static const char *const names[STAMPS] = {
   "start", "small fill", "large fill", "clear pass", "in the empty pass",
   "end of the empty pass", "nothing"};

static uint64_t
now(struct vk *v, PFN_vkGetCalibratedTimestampsEXT get)
{
   VkCalibratedTimestampInfoEXT info = {
      .sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT,
      .timeDomain = VK_TIME_DOMAIN_DEVICE_EXT};
   uint64_t t, dev;
   VK(get(v->dev, 1, &info, &t, &dev));
   return t;
}

int
main(int argc, char **argv)
{
   int rounds = argc > 1 ? atoi(argv[1]) : 1;
   const VkDeviceSize SIZE = (VkDeviceSize)(argc > 2 ? atoi(argv[2]) : 32) << 20;
   const char *ext[] = {VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME};
   struct vk v;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT, NULL, 0, ext, 1);
   VkQueueFamilyProperties fam[8];
   uint32_t n = 8;
   vkGetPhysicalDeviceQueueFamilyProperties(v.pdev, &n, fam);
   printf("valid bits %u, period %g\n", fam[v.family].timestampValidBits,
          v.props.limits.timestampPeriod);
   if (!fam[v.family].timestampValidBits)
      return 1;
   PFN_vkGetCalibratedTimestampsEXT get =
      (void *)vkGetDeviceProcAddr(v.dev, "vkGetCalibratedTimestampsEXT");

   struct buf big = vk_buffer(&v, SIZE, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   struct buf out =
      vk_buffer(&v, STAMPS * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_R8G8B8A8_UNORM,
                            .extent = {DIM, DIM, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
   VkImage img;
   VK(vkCreateImage(v.dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v.dev, img, &req);
   VkDeviceMemory mem = vk_alloc(&v, req, 0);
   VK(vkBindImageMemory(v.dev, img, mem, 0));
   VkImageViewCreateInfo vci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = ici.format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   VkImageView view;
   VK(vkCreateImageView(v.dev, &vci, NULL, &view));

   VkRenderPass rp[2];
   VkFramebuffer fb[2];
   for (int i = 0; i < 2; i++) {
      VkAttachmentDescription at = {
         .format = ici.format,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = i ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .initialLayout =
            i ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
      VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
      VkSubpassDescription sub = {.colorAttachmentCount = 1,
                                  .pColorAttachments = &ref};
      VkRenderPassCreateInfo rpci = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
         .attachmentCount = 1,
         .pAttachments = &at,
         .subpassCount = 1,
         .pSubpasses = &sub};
      VK(vkCreateRenderPass(v.dev, &rpci, NULL, &rp[i]));
      VkFramebufferCreateInfo fbci = {
         .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
         .renderPass = rp[i],
         .attachmentCount = 1,
         .pAttachments = &view,
         .width = DIM,
         .height = DIM,
         .layers = 1};
      VK(vkCreateFramebuffer(v.dev, &fbci, NULL, &fb[i]));
   }

   VkQueryPoolCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_TIMESTAMP,
      .queryCount = STAMPS};
   VkQueryPool pool;
   VK(vkCreateQueryPool(v.dev, &qci, NULL, &pool));

   int bad = 0;
   for (int r = 0; r < rounds && !bad; r++) {
      const VkPipelineStageFlagBits all = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT |
                                             VK_ACCESS_MEMORY_WRITE_BIT};
#define BARRIER()                                                              \
   vkCmdPipelineBarrier(cmd, all, all, 0, 1, &mb, 0, NULL, 0, NULL)
      memset(out.map, 0, STAMPS * 8);
      VkCommandBuffer cmd = vk_begin(&v);
      vkCmdResetQueryPool(cmd, pool, 0, STAMPS);
      BARRIER();
      vkCmdWriteTimestamp(cmd, all, pool, 0);
      vkCmdFillBuffer(cmd, big.buf, 0, 4096, r);
      BARRIER();
      vkCmdWriteTimestamp(cmd, all, pool, 1);
      vkCmdFillBuffer(cmd, big.buf, 0, SIZE, r + 1);
      BARRIER();
      vkCmdWriteTimestamp(cmd, all, pool, 2);
      VkClearValue clear = {.color.float32 = {1, 0, 0, 1}};
      for (int i = 0; i < 2; i++) {
         VkRenderPassBeginInfo bi = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = rp[i],
            .framebuffer = fb[i],
            .renderArea = {{0, 0}, {DIM, DIM}},
            .clearValueCount = 1,
            .pClearValues = &clear};
         vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
         vkCmdWriteTimestamp(cmd, all, pool, 3 + i);
         if (i)
            vkCmdWriteTimestamp(cmd, all, pool, 5);
         vkCmdEndRenderPass(cmd);
         BARRIER();
      }
      vkCmdWriteTimestamp(cmd, all, pool, 6);
      BARRIER();
      vkCmdCopyQueryPoolResults(
         cmd, pool, 0, STAMPS, out.buf, 0, 8,
         VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
      BARRIER();
      uint64_t before = now(&v, get), res[STAMPS];
      vk_run(&v, cmd);
      const uint32_t *w = big.map;
      for (VkDeviceSize i = 0; i < SIZE / 4; i += 1021)
         bad += w[i] != r + 1;
      bad += w[SIZE / 4 - 1] != r + 1;
      uint64_t after = now(&v, get), last = before;
      VK(vkGetQueryPoolResults(v.dev, pool, 0, STAMPS, sizeof res, res, 8,
                               VK_QUERY_RESULT_64_BIT));
      const uint64_t *copy = out.map;
      for (int i = 0; i < STAMPS; i++) {
         const char *what = res[i] < last      ? "  <- before the last one"
                            : res[i] > after   ? "  <- after the end"
                            : copy[i] != res[i] ? "  <- other copy"
                                                : "";
         if (r == rounds - 1 || *what)
            printf("%-22s +%9.1f us%s\n", names[i],
                   (int64_t)(res[i] - before) / 1e3, what);
         bad += *what != 0;
         last = res[i];
      }
      if (r == rounds - 1)
         printf("%-22s +%9.1f us\n", "CPU", (after - before) / 1e3);
   }

   vkDestroyQueryPool(v.dev, pool, NULL);
   for (int i = 0; i < 2; i++) {
      vkDestroyFramebuffer(v.dev, fb[i], NULL);
      vkDestroyRenderPass(v.dev, rp[i], NULL);
   }
   vkDestroyImageView(v.dev, view, NULL);
   vkDestroyImage(v.dev, img, NULL);
   vkFreeMemory(v.dev, mem, NULL);
   vk_buffer_free(&v, &big);
   vk_buffer_free(&v, &out);
   vk_close(&v);
   printf("%s vktime (%d wrong)\n", bad ? "FAIL" : "PASS", bad);
   return bad != 0;
}
