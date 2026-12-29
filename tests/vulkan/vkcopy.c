/* Copy random data buffer -> image -> image -> buffer and compare, for all
 * mip levels and layers of several sizes, then a part of level 0 between
 * different offsets.
 *
 *   vkcopy [-v] */
#include <stdbool.h>
#include <unistd.h>
#include "vkutil.h"

static uint32_t rnd = 1;

static uint32_t
next(void)
{
   rnd ^= rnd << 13;
   rnd ^= rnd >> 17;
   return rnd ^= rnd << 5;
}

struct img {
   VkImage img;
   VkDeviceMemory mem;
};

static struct img
image(struct vk *v, VkFormat f, VkImageType type, VkExtent3D e, uint32_t levels,
      uint32_t layers, VkImageTiling tiling)
{
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = type,
      .format = f,
      .extent = e,
      .mipLevels = levels,
      .arrayLayers = layers,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = tiling,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               (tiling == VK_IMAGE_TILING_LINEAR ? 0
                                                 : VK_IMAGE_USAGE_SAMPLED_BIT)};
   struct img i;
   VK(vkCreateImage(v->dev, &ici, NULL, &i.img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, i.img, &req);
   i.mem = vk_alloc(v, req, 0);
   VK(vkBindImageMemory(v->dev, i.img, i.mem, 0));
   return i;
}

static void
image_free(struct vk *v, struct img *i)
{
   vkDestroyImage(v->dev, i->img, NULL);
   vkFreeMemory(v->dev, i->mem, NULL);
}

static uint32_t
mip(uint32_t x, uint32_t l)
{
   return x >> l ? x >> l : 1;
}

static void
barrier(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect, bool first)
{
   VkImageMemoryBarrier mb = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = first ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask =
         VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img,
      .subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0,
                           VK_REMAINING_ARRAY_LAYERS}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &mb);
}

int
main(int argc, char **argv)
{
   const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
   static const struct {
      VkFormat f;
      const char *name;
      uint32_t bytes, w, h, d, layers;
      bool mips, linear;
   } tests[] = {
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4, 1, 1, 1, 1},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4, 5, 3, 1, 1, true},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4, 64, 64, 1, 1, true},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4, 65, 33, 1, 3, true},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8", 4, 300, 200, 1, 1, true},
      {VK_FORMAT_B8G8R8A8_SRGB, "bgra8", 4, 1031, 70, 1, 6, true},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8 3D", 4, 40, 27, 9, 1, true},
      {VK_FORMAT_R8G8B8A8_UNORM, "rgba8 linear", 4, 123, 45, 1, 1, false, true},
      {VK_FORMAT_R8_UNORM, "r8", 1, 300, 77, 1, 2, true},
      {VK_FORMAT_R8G8_UNORM, "rg8", 2, 131, 260, 1, 1, true},
      {VK_FORMAT_R16G16B16A16_SFLOAT, "rgba16f", 8, 150, 99, 1, 2, true},
      {VK_FORMAT_R32G32B32A32_SFLOAT, "rgba32f", 16, 129, 70, 1, 2, true},
      {VK_FORMAT_D16_UNORM, "d16", 2, 130, 129, 1, 2, true},
      {VK_FORMAT_D32_SFLOAT, "d32", 4, 257, 63, 1, 1, true},
   };
   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);
   int failed = 0;

   for (unsigned t = 0; t < sizeof tests / sizeof *tests; t++) {
      const VkExtent3D e = {tests[t].w, tests[t].h, tests[t].d};
      const VkImageType type = e.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
      const VkImageAspectFlags aspect = tests[t].f == VK_FORMAT_D16_UNORM ||
                                              tests[t].f == VK_FORMAT_D32_SFLOAT
                                           ? VK_IMAGE_ASPECT_DEPTH_BIT
                                           : VK_IMAGE_ASPECT_COLOR_BIT;
      const uint32_t B = tests[t].bytes, layers = tests[t].layers;
      uint32_t levels = 1;
      while (tests[t].mips && (e.width | e.height | e.depth) >> levels)
         levels++;

      VkBufferImageCopy up[16], down[16];
      VkImageCopy ic[16];
      size_t size = 0;
      for (uint32_t l = 0; l < levels; l++) {
         VkExtent3D x = {mip(e.width, l), mip(e.height, l), mip(e.depth, l)};
         VkImageSubresourceLayers sr = {aspect, l, 0, layers};
         /* Rows and slices with a gap that must stay untouched. */
         up[l] = (VkBufferImageCopy){size, x.width + 3, x.height + 2, sr,
                                     {0, 0, 0}, x};
         ic[l] = (VkImageCopy){sr, {0, 0, 0}, sr, {0, 0, 0}, x};
         size += (size_t)(x.width + 3) * (x.height + 2) * x.depth * layers * B;
         size = (size + 15) & ~(size_t)15;
      }
      memcpy(down, up, sizeof up);

      struct buf src = vk_buffer(&v, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      struct buf dst = vk_buffer(&v, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      for (size_t i = 0; i < size; i++)
         ((uint8_t *)src.map)[i] = next() >> 8;
      if (tests[t].f == VK_FORMAT_D32_SFLOAT)
         for (size_t i = 0; i < size / 4; i++)
            ((float *)src.map)[i] = (next() >> 8) / 16777216.0f;
      uint8_t *want = malloc(size);
      memset(want, 0xee, size);
      memset(dst.map, 0xee, size);

      const VkImageTiling tiling = tests[t].linear ? VK_IMAGE_TILING_LINEAR
                                                   : VK_IMAGE_TILING_OPTIMAL;
      struct img a = image(&v, tests[t].f, type, e, levels, layers, tiling);
      struct img b = image(&v, tests[t].f, type, e, levels, layers,
                           VK_IMAGE_TILING_OPTIMAL);

      /* Then move a part of level 0, if there is room. */
      const VkExtent3D pe = {e.width / 2, e.height / 2, 1};
      const VkOffset3D from = {e.width / 3, e.height / 3, e.depth / 2},
                       to = {e.width / 2, e.height / 2, 0};
      const bool part = pe.width && pe.height;
      const uint32_t row = e.width + 3, slice = row * (e.height + 2);

      VkCommandBuffer cmd = vk_begin(&v);
      barrier(cmd, a.img, aspect, true);
      barrier(cmd, b.img, aspect, true);
      vkCmdCopyBufferToImage(cmd, src.buf, a.img, VK_IMAGE_LAYOUT_GENERAL,
                             levels, up);
      barrier(cmd, a.img, aspect, false);
      vkCmdCopyImage(cmd, a.img, VK_IMAGE_LAYOUT_GENERAL, b.img,
                     VK_IMAGE_LAYOUT_GENERAL, levels, ic);
      barrier(cmd, b.img, aspect, false);
      if (part) {
         VkImageSubresourceLayers sr = {aspect, 0, layers - 1, 1},
                                  dr = {aspect, 0, 0, 1};
         VkImageCopy c = {sr, from, dr, to, pe};
         vkCmdCopyImage(cmd, a.img, VK_IMAGE_LAYOUT_GENERAL, b.img,
                        VK_IMAGE_LAYOUT_GENERAL, 1, &c);
         barrier(cmd, b.img, aspect, false);
      }
      vkCmdCopyImageToBuffer(cmd, b.img, VK_IMAGE_LAYOUT_GENERAL, dst.buf,
                             levels, down);
      VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0,
                           NULL);
      vk_run(&v, cmd);

      for (uint32_t l = 0; l < levels; l++) {
         const VkExtent3D x = up[l].imageExtent;
         const size_t r = up[l].bufferRowLength * B,
                      s = r * up[l].bufferImageHeight;
         for (uint32_t z = 0; z < x.depth * layers; z++)
            for (uint32_t y = 0; y < x.height; y++) {
               size_t o = up[l].bufferOffset + z * s + y * r;
               memcpy(want + o, (uint8_t *)src.map + o, x.width * B);
            }
      }
      if (part)
         for (uint32_t y = 0; y < pe.height; y++)
            memcpy(want + ((to.y + y) * row + to.x) * (size_t)B,
                   (uint8_t *)src.map +
                      ((from.z + layers - 1) * (size_t)slice +
                       (from.y + y) * row + from.x) * B,
                   pe.width * B);

      size_t bad = 0, at = 0;
      for (size_t i = size; i--;)
         if (want[i] != ((uint8_t *)dst.map)[i])
            bad++, at = i;
      if (bad || verbose)
         printf("%s %ux%ux%u, %u layers, %u levels: %zu of %zu bytes wrong, "
                "first at %zu\n",
                tests[t].name, e.width, e.height, e.depth, layers, levels, bad,
                size, at);
      failed += bad != 0;

      free(want);
      image_free(&v, &a);
      image_free(&v, &b);
      vk_buffer_free(&v, &src);
      vk_buffer_free(&v, &dst);
   }
   vk_close(&v);
   printf("%s vkcopy\n", failed ? "FAIL" : "PASS");
   return failed != 0;
}
