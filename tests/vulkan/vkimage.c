/* Storage images and textures in compute shaders.
 *
 *   vkimage FIRST LAST OUT        formats of the table below: a shader writes
 *                                 level 1 of an array image, another reads it
 *                                 as storage image and as texture
 *   vkimage -c FIRST LAST A B     compare two such files
 *   vkimage -a                    atomics, checked here */
#include <math.h>
#include <stdbool.h>
#include "vkutil.h"

#include "stor.h"
static const uint32_t atomic_cs[] =
#include "imgatomic.comp.h"
   ;

#define W 75
#define H 53
#define LAYERS 3
#define COUNT (W * H * LAYERS * 16)
#define NFMT (int)(sizeof formats / sizeof formats[0])

static bool
integer(int t)
{
   return formats[t].kind >= 2;
}

static int
compare(int first, int last, const char *a, const char *b)
{
   static const char *const names[] = {"imageLoad", "texelFetch", "texture",
                                       "size"};
   static uint32_t x[COUNT], y[COUNT];
   FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
   int failed = 0;
   for (int t = first; t <= last; t++) {
      if (!fa || !fb || fread(x, sizeof x, 1, fa) != 1 ||
          fread(y, sizeof y, 1, fb) != 1)
         return printf("FAIL short file\n"), 1;
      printf("%-15s", formats[t].name);
      for (unsigned k = 0; k < 4; k++) {
         double worst = 0;
         unsigned bad = 0, nonzero = 0, at = 0;
         for (unsigned i = 0; i < COUNT; i++) {
            if (i / 4 % 4 != k)
               continue;
            float fx, fy;
            memcpy(&fx, &x[i], 4);
            memcpy(&fy, &y[i], 4);
            nonzero += x[i] != 0;
            double d = integer(t) ? fabs((double)x[i] - y[i])
                                  : fabs((double)fx - fy);
            double limit = integer(t) || k == 3 ? 0
                           : k == 2             ? formats[t].step + 5e-3
                                                : formats[t].step;
            if (!(d <= limit) && !bad++)
               at = i;
            if (!(d <= worst))
               worst = d;
         }
         printf(" %s %s %.2g", names[k], bad || !nonzero ? "FAIL" : "ok", worst);
         if (bad)
            printf(" (%u, first %u,%u,%u)", bad, at / 16 % W, at / 16 / W % H,
                   at / 16 / W / H);
         failed |= bad || !nonzero;
      }
      printf("\n");
   }
   return failed;
}

static VkDescriptorSetLayout set_layout;
static VkPipelineLayout layout;
static VkDescriptorSet set;

static void
make_layout(struct vk *v, bool atomics)
{
   VkDescriptorSetLayoutBinding bind[3] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, atomics ? 2 : 1,
       VK_SHADER_STAGE_COMPUTE_BIT},
      {1, atomics ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                  : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_COMPUTE_BIT},
      {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo slci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 3,
      .pBindings = bind};
   VK(vkCreateDescriptorSetLayout(v->dev, &slci, NULL, &set_layout));
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &set_layout};
   VK(vkCreatePipelineLayout(v->dev, &plci, NULL, &layout));
   VkDescriptorPoolSize sizes[3] = {
      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 3,
      .pPoolSizes = sizes};
   VkDescriptorPool pool;
   VK(vkCreateDescriptorPool(v->dev, &dpci, NULL, &pool));
   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &set_layout};
   VK(vkAllocateDescriptorSets(v->dev, &dsai, &set));
}

static VkPipeline
pipeline(struct vk *v, const uint32_t *code, size_t size)
{
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = vk_shader(v, code, size),
                .pName = "main"},
      .layout = layout};
   VkPipeline pipe;
   VK(vkCreateComputePipelines(v->dev, VK_NULL_HANDLE, 1, &cpci, NULL, &pipe));
   return pipe;
}

/* The view shows the last level. */
static VkImageView
image(struct vk *v, VkFormat f, VkImageType type, VkExtent3D e, unsigned levels,
      unsigned layers, VkImage *out)
{
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = type,
      .format = f,
      .extent = e,
      .mipLevels = levels,
      .arrayLayers = layers,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   VK(vkCreateImage(v->dev, &ici, NULL, out));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, *out, &req);
   VK(vkBindImageMemory(v->dev, *out, vk_alloc(v, req, 0), 0));
   VkImageViewCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = *out,
      .viewType = type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D
                  : layers > 1             ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                           : VK_IMAGE_VIEW_TYPE_2D,
      .format = f,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 1, 0, layers}};
   VkImageView view;
   VK(vkCreateImageView(v->dev, &ci, NULL, &view));
   return view;
}

static void
barrier(VkCommandBuffer cmd, VkImage img, bool first)
{
   VkImageMemoryBarrier mb = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = first ? 0 : VK_ACCESS_MEMORY_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
      .oldLayout = first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                           VK_REMAINING_MIP_LEVELS, 0,
                           VK_REMAINING_ARRAY_LAYERS}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                        1, &mb);
}

static void
write_set(struct vk *v, unsigned binding, VkDescriptorType type, unsigned n,
          const VkDescriptorImageInfo *ii, const VkDescriptorBufferInfo *bi)
{
   VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = set,
                             .dstBinding = binding,
                             .descriptorCount = n,
                             .descriptorType = type,
                             .pImageInfo = ii,
                             .pBufferInfo = bi};
   vkUpdateDescriptorSets(v->dev, 1, &w, 0, NULL);
}

static void
dispatch(VkCommandBuffer cmd, VkPipeline p, unsigned x, unsigned y, unsigned z)
{
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1,
                           &set, 0, NULL);
   vkCmdDispatch(cmd, x, y, z);
}

static int
atomics(struct vk *v)
{
   VkImage img[3];
   VkDescriptorImageInfo ii[3];
   make_layout(v, true);
   for (unsigned i = 0; i < 3; i++) {
      ii[i] = (VkDescriptorImageInfo){
         .imageView = image(v, VK_FORMAT_R32_UINT,
                            i == 2 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
                            (VkExtent3D){16, 16, i == 2 ? 2 : 1}, 1, 1, &img[i]),
         .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
   }
   struct buf out = vk_buffer(v, 65536, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                           VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   memset(out.map, 0, 65536);
   VkDescriptorBufferInfo bi = {out.buf, 0, 256};
   write_set(v, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, ii, NULL);
   write_set(v, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, ii + 2, NULL);
   write_set(v, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, NULL, &bi);
   VkPipeline p = pipeline(v, atomic_cs, sizeof atomic_cs);

   VkCommandBuffer cmd = vk_begin(v);
   const VkClearColorValue zero = {0};
   const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   for (unsigned i = 0; i < 3; i++) {
      barrier(cmd, img[i], true);
      vkCmdClearColorImage(cmd, img[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
      barrier(cmd, img[i], false);
   }
   dispatch(cmd, p, 8, 8, 1);
   for (unsigned i = 0; i < 3; i++) {
      VkBufferImageCopy r = {
         .bufferOffset = 1024 * (i + 1),
         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .imageExtent = {16, 16, i == 2 ? 2 : 1}};
      barrier(cmd, img[i], false);
      vkCmdCopyImageToBuffer(cmd, img[i], VK_IMAGE_LAYOUT_GENERAL, out.buf, 1, &r);
   }
   vk_run(v, cmd);

   static uint32_t want[2][2][16][16];
   for (unsigned y = 0; y < 64; y++) {
      for (unsigned x = 0; x < 64; x++) {
         unsigned k = x / 8 & 1;
         want[0][k][y & 15][x & 15] += x + 1;
         uint32_t *m = &want[1][k][y & 15][x & 15];
         *m = *m > x * 100 + y ? *m : x * 100 + y;
      }
   }
   const uint32_t *res = out.map;
   unsigned bad = res[0] != 2048 || res[1] != 2048 || res[2] != 2;
   if (bad)
      printf("counters %u %u, depth %u\n", res[0], res[1], res[2]);
   for (unsigned i = 0; i < 1024; i++) {
      uint32_t w = ((uint32_t *)want)[i];
      if (res[256 + i] != w && bad++ < 8)
         printf("[%u] = %u, expected %u\n", i, res[256 + i], w);
   }
   printf("%s vkimage atomics\n", bad ? "FAIL" : "PASS");
   return bad != 0;
}

int
main(int argc, char **argv)
{
   if (argc == 6 && !strcmp(argv[1], "-c"))
      return compare(atoi(argv[2]), atoi(argv[3]), argv[4], argv[5]);
   struct vk v;
   if (argc == 2 && !strcmp(argv[1], "-a")) {
      vk_open(&v, VK_QUEUE_GRAPHICS_BIT);
      return atomics(&v);
   }
   if (argc != 4)
      return fprintf(stderr, "usage: see vkimage.c\n"), 1;
   const int first = atoi(argv[1]), last = atoi(argv[2]);
   if (first < 0 || last >= NFMT)
      return 1;
   FILE *file = fopen(argv[3], "wb");
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);
   make_layout(&v, false);

   struct buf out = vk_buffer(&v, COUNT * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   for (int t = first; t <= last; t++) {
      VkFormatProperties props;
      vkGetPhysicalDeviceFormatProperties(v.pdev, formats[t].f, &props);
      if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
         printf("%s is not a storage format\n", formats[t].name);
         return 2;
      }
      const bool linear = props.optimalTilingFeatures &
                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
      VkSamplerCreateInfo sci = {
         .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
         .magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
         .minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST};
      if (formats[t].kind < 2 && formats[t].filter32)
         sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
      VkSampler sampler;
      VK(vkCreateSampler(v.dev, &sci, NULL, &sampler));
      VkImage img;
      VkImageView view = image(&v, formats[t].f, VK_IMAGE_TYPE_2D,
                               (VkExtent3D){2 * W, 2 * H, 1}, 2, LAYERS, &img);
      VkDescriptorImageInfo ii = {sampler, view, VK_IMAGE_LAYOUT_GENERAL};
      VkDescriptorBufferInfo bi = {out.buf, 0, COUNT * 4};
      write_set(&v, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, &ii, NULL);
      write_set(&v, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, &ii, NULL);
      write_set(&v, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, NULL, &bi);
      memset(out.map, 0, COUNT * 4);

      VkPipeline store = pipeline(&v, formats[t].code[0], formats[t].size[0]);
      VkPipeline load = pipeline(&v, formats[t].code[1], formats[t].size[1]);
      VkCommandBuffer cmd = vk_begin(&v);
      barrier(cmd, img, true);
      dispatch(cmd, store, (W + 7) / 8 + 1, (H + 7) / 8 + 1, LAYERS + 1);
      barrier(cmd, img, false);
      dispatch(cmd, load, (W + 7) / 8, (H + 7) / 8, LAYERS);
      vk_run(&v, cmd);
      fwrite(out.map, COUNT * 4, 1, file);
   }
   fclose(file);
   printf("PASS vkimage\n");
   return 0;
}
