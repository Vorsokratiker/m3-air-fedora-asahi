/* Render passes that the driver may merge: random sequences of passes over
 * two pairs of a colour and a depth image, with load or clear, whole or partial
 * render areas, clears of rectangles, and copies in between. The result has to
 * be that of a model on the CPU. HK_G15_NO_MERGE=1 turns merging off.
 * Usage: vkmerge [sequences [seed]] */
#include "vkutil.h"
#include <string.h>

#define W 200
#define H 120
#define PAIRS 2

static uint32_t state = 1;
static uint32_t
rnd(uint32_t n)
{
   state ^= state << 13;
   state ^= state >> 17;
   state ^= state << 5;
   return (state >> 3) % n;
}

static uint32_t color[PAIRS][H][W], copy[H][W];
static float depth[PAIRS][H][W];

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
transition(VkCommandBuffer cmd, VkImage img, bool z, VkImageLayout from,
           VkImageLayout to)
{
   VkImageMemoryBarrier b = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
      .oldLayout = from,
      .newLayout = to,
      .image = img,
      .subresourceRange = {z ? VK_IMAGE_ASPECT_DEPTH_BIT
                             : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                        1, &b);
}

static void
read_image(VkCommandBuffer cmd, VkImage img, bool z, VkBuffer buf)
{
   const VkImageLayout l = z ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                             : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   transition(cmd, img, z, l, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
   VkBufferImageCopy c = {.imageSubresource = {z ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                 : VK_IMAGE_ASPECT_COLOR_BIT,
                                               0, 0, 1},
                          .imageExtent = {W, H, 1}};
   vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf,
                          1, &c);
   transition(cmd, img, z, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, l);
}

static VkRect2D
rect(VkRect2D in)
{
   const uint32_t w = 1 + rnd(in.extent.width), h = 1 + rnd(in.extent.height);
   return (VkRect2D){{in.offset.x + rnd(in.extent.width - w + 1),
                      in.offset.y + rnd(in.extent.height - h + 1)}, {w, h}};
}

static uint32_t
random_color(VkClearValue *c)
{
   const uint32_t v = rnd(1u << 24) | rnd(256) << 24;
   for (int i = 0; i < 4; i++)
      c->color.float32[i] = (v >> (8 * i) & 255) / 255.0f;
   return v;
}

static void
fill(int p, VkRect2D r, bool c, uint32_t v, bool z, float d)
{
   for (uint32_t y = r.offset.y; y < r.offset.y + r.extent.height; y++)
      for (uint32_t x = r.offset.x; x < r.offset.x + r.extent.width; x++) {
         if (c)
            color[p][y][x] = v;
         if (z)
            depth[p][y][x] = d;
      }
}

int
main(int argc, char **argv)
{
   const int sequences = argc > 1 ? atoi(argv[1]) : 200;
   const uint32_t seed = argc > 2 ? atoi(argv[2]) : 1;
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   VkImage img[PAIRS][2];
   VkImageView view[PAIRS][2];
   for (int i = 0; i < PAIRS * 2; i++) {
      const bool z = i & 1;
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = z ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM,
         .extent = {W, H, 1},
         .mipLevels = 1,
         .arrayLayers = 1,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                  (z ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                     : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)};
      VK(vkCreateImage(v.dev, &ici, NULL, &img[i / 2][z]));
      VkMemoryRequirements req;
      vkGetImageMemoryRequirements(v.dev, img[i / 2][z], &req);
      VK(vkBindImageMemory(v.dev, img[i / 2][z], vk_alloc(&v, req, 0), 0));
      VkImageViewCreateInfo vci = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
         .image = img[i / 2][z],
         .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = ici.format,
         .subresourceRange = {z ? VK_IMAGE_ASPECT_DEPTH_BIT
                                : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      VK(vkCreateImageView(v.dev, &vci, NULL, &view[i / 2][z]));
   }

   /* Load operations: bit 0 clears the colour, bit 1 the depth */
   VkRenderPass rp[4];
   VkFramebuffer fb[PAIRS];
   for (int i = 0; i < 4; i++) {
      VkAttachmentDescription at[2];
      for (int z = 0; z < 2; z++) {
         const VkImageLayout l =
            z ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
              : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
         at[z] = (VkAttachmentDescription){
            .format = z ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = i >> z & 1 ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                 : VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = l,
            .finalLayout = l};
      }
      VkAttachmentReference ref[2] = {
         {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
         {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
      VkSubpassDescription sub = {.colorAttachmentCount = 1,
                                  .pColorAttachments = &ref[0],
                                  .pDepthStencilAttachment = &ref[1]};
      VkRenderPassCreateInfo rpci = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
         .attachmentCount = 2,
         .pAttachments = at,
         .subpassCount = 1,
         .pSubpasses = &sub};
      VK(vkCreateRenderPass(v.dev, &rpci, NULL, &rp[i]));
   }
   for (int p = 0; p < PAIRS; p++) {
      VkFramebufferCreateInfo fbci = {
         .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
         .renderPass = rp[0],
         .attachmentCount = 2,
         .pAttachments = view[p],
         .width = W,
         .height = H,
         .layers = 1};
      VK(vkCreateFramebuffer(v.dev, &fbci, NULL, &fb[p]));
   }

   struct buf out = vk_buffer(&v, W * H * 4 * (2 * PAIRS + 1),
                              VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   struct buf mid = vk_buffer(&v, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   const VkRect2D whole = {{0, 0}, {W, H}};
   int wrong = 0;
   for (int s = 0; s < sequences && !wrong; s++) {
      state = seed * 7919 + s * 104729 + 1;
      VkCommandBuffer cmd = vk_begin(&v);
      bool copied = false;
      int p = 0;
      const int n = PAIRS + 1 + rnd(24);
      for (int i = 0; i < n; i++) {
         /* The first passes clear everything */
         const bool first = i < PAIRS;
         if (first) {
            p = i;
            for (int z = 0; z < 2; z++)
               transition(cmd, img[p][z], z, VK_IMAGE_LAYOUT_UNDEFINED,
                          z ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                            : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
         } else if (!rnd(4)) {
            p = rnd(PAIRS);
         }
         const int ops = first ? 3 : rnd(3) ? 0 : rnd(4);
         const VkRect2D area = first || rnd(3) ? whole : rect(whole);
         VkClearValue clear[2] = {0};
         const uint32_t c = random_color(&clear[0]);
         clear[1].depthStencil.depth = rnd(257) / 256.0f;
         VkRenderPassBeginInfo bi = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = rp[ops],
            .framebuffer = fb[p],
            .renderArea = area,
            .clearValueCount = 2,
            .pClearValues = clear};
         vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
         fill(p, area, ops & 1, c, ops & 2, clear[1].depthStencil.depth);
         for (int k = rnd(4); k > 0; k--) {
            const int what = 1 + rnd(3);
            const VkRect2D r = rect(area);
            VkClearAttachment ca[2] = {
               {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT},
               {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT}};
            const uint32_t rc = random_color(&ca[0].clearValue);
            ca[1].clearValue.depthStencil.depth = rnd(257) / 256.0f;
            VkClearRect cr = {r, 0, 1};
            vkCmdClearAttachments(cmd, what == 3 ? 2 : 1, &ca[what == 2], 1,
                                  &cr);
            fill(p, r, what & 1, rc, what & 2,
                 ca[1].clearValue.depthStencil.depth);
         }
         vkCmdEndRenderPass(cmd);
         if (rnd(2))
            barrier(cmd);
         /* A copy sees the passes before it and not those after it */
         if (!first && !rnd(8)) {
            read_image(cmd, img[p][0], false, mid.buf);
            memcpy(copy, color[p], sizeof(copy));
            copied = true;
         }
      }
      for (int i = 0; i < PAIRS * 2; i++) {
         const bool z = i & 1;
         transition(cmd, img[i / 2][z], z,
                    z ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                      : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
         VkBufferImageCopy c = {
            .bufferOffset = (VkDeviceSize)i * W * H * 4,
            .imageSubresource = {z ? VK_IMAGE_ASPECT_DEPTH_BIT
                                   : VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {W, H, 1}};
         vkCmdCopyImageToBuffer(cmd, img[i / 2][z],
                                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out.buf,
                                1, &c);
      }
      vk_run(&v, cmd);

      for (int i = 0; i < PAIRS * 2; i++) {
         const uint32_t *got = (const uint32_t *)out.map + i * W * H;
         const uint32_t *want = i & 1 ? (const uint32_t *)depth[i / 2]
                                      : &color[i / 2][0][0];
         for (int x = 0; x < W * H; x++) {
            if (got[x] != want[x] && !wrong++)
               printf("sequence %d, %s %d at %d,%d: %08x instead of %08x\n", s,
                      i & 1 ? "depth" : "colour", i / 2, x % W, x / W, got[x],
                      want[x]);
         }
      }
      if (copied && memcmp(mid.map, copy, sizeof(copy)) && !wrong++)
         printf("sequence %d: wrong copy\n", s);
   }
   printf("%s vkmerge (%d wrong)\n", wrong ? "FAIL" : "PASS", wrong);
   vk_close(&v);
   return !!wrong;
}
