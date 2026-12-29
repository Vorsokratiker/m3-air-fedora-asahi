/* Decode block-compressed textures filled with random blocks, with all mip
 * levels: every level is blitted 1:1 into an RGBA32F image and copied out.
 *
 *   vkbc FIRST LAST OUT        formats of the table below
 *   vkbc -c FIRST LAST A B     compare two such files */
#include <math.h>
#include <stdbool.h>
#include "vkutil.h"

#define W 60
#define H 44
#define LEVELS 5

static const struct {
   VkFormat f;
   const char *name;
   unsigned bytes;
   float limit;
} formats[] = {
#define F(f, b, l) {VK_FORMAT_##f, #f, b, l}
   F(BC1_RGB_UNORM_BLOCK, 8, .012),   F(BC1_RGBA_SRGB_BLOCK, 8, .02),
   F(BC2_UNORM_BLOCK, 16, .012),      F(BC3_UNORM_BLOCK, 16, .012),
   /* BC4 and BC5: both are up to .006 (unorm), .015 (snorm) off the exact
    * value, in different directions. */
   F(BC3_SRGB_BLOCK, 16, .02),        F(BC4_UNORM_BLOCK, 8, .012),
   F(BC4_SNORM_BLOCK, 8, .03),        F(BC5_UNORM_BLOCK, 16, .012),
   F(BC5_SNORM_BLOCK, 16, .03),      F(BC7_UNORM_BLOCK, 16, .002),
   F(BC7_SRGB_BLOCK, 16, .004),       F(BC6H_UFLOAT_BLOCK, 16, .001),
   F(BC6H_SFLOAT_BLOCK, 16, .001),
};

static uint32_t rnd = 1;
static uint32_t
next(void)
{
   rnd ^= rnd << 13;
   rnd ^= rnd >> 17;
   return rnd ^= rnd << 5;
}

static uint32_t
mip(uint32_t x, unsigned l)
{
   return x >> l ? x >> l : 1;
}

static int
compare(int first, int last, const char *a, const char *b)
{
   FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
   int failed = !fa || !fb;
   for (int t = first; t <= last && fa && fb; t++) {
      float worst = 0;
      unsigned bad = 0, at[3] = {0};
      for (unsigned l = 0; l < LEVELS; l++) {
         for (unsigned i = 0; i < mip(W, l) * mip(H, l); i++) {
            float x[4], y[4];
            if (fread(x, 16, 1, fa) != 1 || fread(y, 16, 1, fb) != 1)
               return printf("FAIL short file\n"), 1;
            for (unsigned c = 0; c < 4; c++) {
               /* relative for large (HDR) values */
               float d = fabsf(x[c] - y[c]) / fmaxf(1, fabsf(x[c]));
               if (!(d <= formats[t].limit) && !bad++)
                  at[0] = l, at[1] = i % mip(W, l), at[2] = i / mip(W, l);
               if (!(d <= worst))
                  worst = d;
            }
         }
      }
      printf("%s %s: max %g, %u over %g, first level %u at %u,%u\n",
             bad ? "FAIL" : "ok", formats[t].name, worst, bad,
             formats[t].limit, at[0], at[1], at[2]);
      failed |= bad != 0;
   }
   return failed;
}

static VkImage
image(struct vk *v, VkFormat f, VkImageUsageFlags usage)
{
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = f,
                            .extent = {W, H, 1},
                            .mipLevels = LEVELS,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .usage = usage};
   VkImage img;
   VK(vkCreateImage(v->dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, img, &req);
   VK(vkBindImageMemory(v->dev, img, vk_alloc(v, req, 0), 0));
   return img;
}

static void
barrier(VkCommandBuffer cmd, VkImage img, bool first)
{
   VkImageMemoryBarrier mb = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = first ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, LEVELS, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &mb);
}

int
main(int argc, char **argv)
{
   if (argc == 6 && !strcmp(argv[1], "-c"))
      return compare(atoi(argv[2]), atoi(argv[3]), argv[4], argv[5]);
   if (argc != 4)
      return fprintf(stderr, "usage: see vkbc.c\n"), 1;
   const int first = atoi(argv[1]), last = atoi(argv[2]);
   FILE *out = fopen(argv[3], "wb");
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   for (int t = first; t <= last; t++) {
      rnd = t + 1;
      VkFormatProperties props;
      vkGetPhysicalDeviceFormatProperties(v.pdev, formats[t].f, &props);
      if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT)) {
         printf("%s cannot be blitted\n", formats[t].name);
         return 2;
      }
      VkImage src = image(&v, formats[t].f, VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      VkImage dst = image(&v, VK_FORMAT_R32G32B32A32_SFLOAT,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      struct buf in = vk_buffer(&v, 65536, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      struct buf res = vk_buffer(&v, 65536, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      for (unsigned i = 0; i < 65536 / 4; i++)
         ((uint32_t *)in.map)[i] = next();
      /* A first byte of 0 is BC7's reserved mode. The GPU returns alpha 1 for
       * it, lavapipe 0. */
      for (unsigned i = 0; i < 65536 && formats[t].bytes == 16; i += 16)
         ((uint8_t *)in.map)[i] |= !((uint8_t *)in.map)[i];

      VkBufferImageCopy up[LEVELS], down[LEVELS];
      VkImageBlit blit[LEVELS];
      VkDeviceSize in_size = 0, out_size = 0;
      for (unsigned l = 0; l < LEVELS; l++) {
         const uint32_t w = mip(W, l), h = mip(H, l);
         const VkImageSubresourceLayers sub = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
         up[l] = (VkBufferImageCopy){
            .bufferOffset = in_size, .imageSubresource = sub, .imageExtent = {w, h, 1}};
         down[l] = (VkBufferImageCopy){
            .bufferOffset = out_size, .imageSubresource = sub, .imageExtent = {w, h, 1}};
         blit[l] = (VkImageBlit){.srcSubresource = sub,
                                 .srcOffsets = {{0, 0, 0}, {w, h, 1}},
                                 .dstSubresource = sub,
                                 .dstOffsets = {{0, 0, 0}, {w, h, 1}}};
         in_size += (w + 3) / 4 * ((h + 3) / 4) * formats[t].bytes;
         out_size += w * h * 16;
      }
      const VkImageLayout general = VK_IMAGE_LAYOUT_GENERAL;
      VkCommandBuffer cmd = vk_begin(&v);
      barrier(cmd, src, true);
      barrier(cmd, dst, true);
      vkCmdCopyBufferToImage(cmd, in.buf, src, general, LEVELS, up);
      barrier(cmd, src, false);
      vkCmdBlitImage(cmd, src, general, dst, general, LEVELS, blit,
                     VK_FILTER_NEAREST);
      barrier(cmd, dst, false);
      vkCmdCopyImageToBuffer(cmd, dst, general, res.buf, LEVELS, down);
      vk_run(&v, cmd);
      fwrite(res.map, out_size, 1, out);
      vkDestroyImage(v.dev, src, NULL);
      vkDestroyImage(v.dev, dst, NULL);
      vk_buffer_free(&v, &in);
      vk_buffer_free(&v, &res);
   }
   fclose(out);
   printf("PASS vkbc\n");
   return 0;
}
