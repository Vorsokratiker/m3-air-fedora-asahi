/* Draw into several colour targets, or only a depth buffer, in two render passes:
 * the first clears all of them, the second keeps the even ones, clears the odd
 * ones and blends. Writes the raw pixels of all targets to OUT.
 *
 *   vkmrt [-l] [-o] [-m] [-y] SET OUT
 *     -l  linear instead of tiled images
 *     -o  the second target is VK_ATTACHMENT_UNUSED
 *     -m  draw into mip level 2 of images with 4 levels
 *     -y  draw into layer 1 of images with 3 layers
 *     -s  also use a stencil buffer (S8), counted up by the first pass; the
 *         second draws where it was, and inverts the rest of its triangle
 *     -S  the same with D32_SFLOAT_S8_UINT
 *     -a  the second pass only renders to a part of the targets
 *     -M  4 samples, resolved with vkCmdResolveImage; stencil is used but not
 *         written to OUT
 *     -R  4 samples, resolved at the end of the second pass
 *     -L  draw a line strip, -P  draw points instead of a triangle
 *     -b  read the colour targets through a blit: mirrored, a part of the
 *         size at an offset, linear filter if the format has it
 *   vkmrt -c SET A B             compare two such files */
#include <math.h>
#include <stdbool.h>
#include <unistd.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "mrt.vert.h"
   ;
static const uint32_t fs[] =
#include "mrt.frag.h"
   ;

static const uint32_t fs_uint[] =
#include "mrtu.frag.h"
   ;
static const uint32_t fs_sint[] =
#include "mrti.frag.h"
   ;

#define W 200
#define H 120
#define MAX 5

struct format {
   VkFormat f;
   const char *name;
   unsigned bytes;
   /* 8: bytes, a: 10/10/10/2, h: half, f: float, z: depth, b: 11/11/10 float,
    * 1: 16-bit, 2: 32-bit integers; upper case: integer formats */
   char kind;
   float limit;
};
#define F(f, b, k, l) {VK_FORMAT_##f, #f, b, k, l}
static const struct format sets[][MAX] = {
   {F(R8G8B8A8_UNORM, 4, '8', 2), F(B8G8R8A8_UNORM, 4, '8', 2)},
   {F(R8G8_UNORM, 2, '8', 2), F(A2B10G10R10_UNORM_PACK32, 4, 'a', 2),
    F(R16G16B16A16_SFLOAT, 8, 'h', 2e-3), F(R8_UNORM, 1, '8', 2)},
   {F(R8G8B8A8_SRGB, 4, '8', 2), F(R32G32B32A32_SFLOAT, 16, 'f', 1e-3),
    F(B8G8R8A8_SRGB, 4, '8', 2)},
   {F(R16G16B16A16_SFLOAT, 8, 'h', 2e-3), F(R16G16B16A16_SFLOAT, 8, 'h', 2e-3),
    F(A2R10G10B10_UNORM_PACK32, 4, 'a', 2), F(R8G8B8A8_UNORM, 4, '8', 2)},
   {F(R32G32B32A32_SFLOAT, 16, 'f', 1e-3), F(R32G32B32A32_SFLOAT, 16, 'f', 1e-3)},
   /* depth only, without a fragment shader */
   {F(D32_SFLOAT, 4, 'z', 1e-5)},
   {F(D16_UNORM, 2, 'z', 2e-5)},
   {F(R16G16B16A16_SFLOAT, 8, 'h', 2e-3), F(R8G8B8A8_SRGB, 4, '8', 2)},
   /* 8 */
   {F(R16_SFLOAT, 2, 'h', 2e-3), F(R16G16_SFLOAT, 4, 'h', 2e-3),
    F(B10G11R11_UFLOAT_PACK32, 4, 'a', 16)},
   {F(R32_SFLOAT, 4, 'f', 1e-3), F(R32G32_SFLOAT, 8, 'f', 1e-3)},
   {F(R16_UNORM, 2, '1', 8), F(R16G16_UNORM, 4, '1', 8),
    F(R16G16B16A16_UNORM, 8, '1', 8)},
   {F(R8_SNORM, 1, 's', 2), F(R8G8_SNORM, 2, 's', 2),
    F(R8G8B8A8_SNORM, 4, 's', 2), F(R16G16_SNORM, 4, 't', 8)},
   /* 12: unsigned */
   {F(R8_UINT, 1, '8', 0), F(R8G8_UINT, 2, '8', 0), F(R16_UINT, 2, '1', 0),
    F(R8G8B8A8_UINT, 4, '8', 0)},
   {F(R32_UINT, 4, '2', 0), F(R16G16_UINT, 4, '1', 0),
    F(R32G32_UINT, 8, '2', 0), F(R16G16B16A16_UINT, 8, '1', 0)},
   {F(R32G32B32A32_UINT, 16, '2', 0), F(A2B10G10R10_UINT_PACK32, 4, 'a', 0)},
   /* 15: signed */
   {F(R8_SINT, 1, '8', 0), F(R8G8_SINT, 2, '8', 0), F(R16_SINT, 2, '1', 0),
    F(R8G8B8A8_SINT, 4, '8', 0)},
   {F(R32_SINT, 4, '2', 0), F(R16G16_SINT, 4, '1', 0),
    F(R32G32_SINT, 8, '2', 0), F(R16G16B16A16_SINT, 8, '1', 0)},
   {F(R32G32B32A32_SINT, 16, '2', 0)},
};
#define NSETS (sizeof sets / sizeof *sets)

static float
half(uint16_t h)
{
   int e = h >> 10 & 31, m = h & 1023;
   float v = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24);
   return h >> 15 ? -v : v;
}

static unsigned
decode(const struct format *f, const uint8_t *p, float out[4])
{
   uint32_t w;
   switch (f->kind) {
   case '8':
      for (unsigned i = 0; i < f->bytes; i++)
         out[i] = p[i];
      return f->bytes;
   case 'a':
      memcpy(&w, p, 4);
      for (unsigned i = 0; i < 4; i++)
         out[i] = w >> 10 * i & (i == 3 ? 3 : 1023);
      return 4;
   case 's':
      for (unsigned i = 0; i < f->bytes; i++)
         out[i] = (int8_t)p[i];
      return f->bytes;
   case '1':
   case 't':
      for (unsigned i = 0; i < f->bytes / 2; i++) {
         uint16_t v = p[2 * i] | p[2 * i + 1] << 8;
         out[i] = f->kind == 't' ? (int16_t)v : v;
      }
      return f->bytes / 2;
   case '2':
      for (unsigned i = 0; i < f->bytes / 4; i++) {
         memcpy(&w, p + 4 * i, 4);
         out[i] = w;
      }
      return f->bytes / 4;
   case 'z':
      if (f->bytes == 4)
         memcpy(out, p, 4);
      else
         out[0] = (p[0] | p[1] << 8) / 65535.f;
      return 1;
   case 'h':
      for (unsigned i = 0; i < f->bytes / 2; i++)
         out[i] = half(p[2 * i] | p[2 * i + 1] << 8);
      return f->bytes / 2;
   default:
      memcpy(out, p, f->bytes);
      return f->bytes / 4;
   }
}

static int
compare(const struct format *set, const char *a, const char *b)
{
   FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
   int failed = !fa || !fb;
   for (unsigned t = 0; t < MAX && set[t].bytes && !failed; t++) {
      float worst = 0;
      unsigned bad = 0, x = 0, y = 0;
      for (unsigned i = 0; i < W * H; i++) {
         uint8_t pa[16], pb[16];
         float va[4], vb[4];
         if (fread(pa, set[t].bytes, 1, fa) != 1 ||
             fread(pb, set[t].bytes, 1, fb) != 1)
            return printf("FAIL short file\n"), 1;
         unsigned n = decode(&set[t], pa, va);
         decode(&set[t], pb, vb);
         for (unsigned c = 0; c < n; c++) {
            float d = fabsf(va[c] - vb[c]);
            if (!(d <= set[t].limit) && !bad++)
               x = i % W, y = i / W;
            if (!(d <= worst))
               worst = d;
         }
      }
      printf("%s target %u %s: max %g, %u over %g", bad ? "FAIL" : "ok", t,
             set[t].name, worst, bad, set[t].limit);
      printf(bad ? ", first %u,%u\n" : "\n", x, y);
      failed |= bad != 0;
   }
   return failed;
}

int
main(int argc, char **argv)
{
   bool linear = false, hole = false, cmp = false, part = false, blit = false;
   unsigned level = 0, layer = 0;
   VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
   bool resolve_pass = false;
   VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkFormat stencil = VK_FORMAT_UNDEFINED;
   int opt;
   while ((opt = getopt(argc, argv, "locmysSabLPMR")) != -1) {
      if (opt == 'M' || opt == 'R')
         samples = VK_SAMPLE_COUNT_4_BIT;
      resolve_pass |= opt == 'R';
      if (opt == 'L')
         topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
      if (opt == 'P')
         topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
      part |= opt == 'a';
      blit |= opt == 'b';
      if (opt == 's')
         stencil = VK_FORMAT_S8_UINT;
      if (opt == 'S')
         stencil = VK_FORMAT_D32_SFLOAT_S8_UINT;
      if (opt == 'm')
         level = 2;
      if (opt == 'y')
         layer = 1;
      linear |= opt == 'l';
      hole |= opt == 'o';
      cmp |= opt == 'c';
   }
   if (argc - optind != (cmp ? 3 : 2))
      return fprintf(stderr, "usage: see vkmrt.c\n"), 1;
   struct format set[MAX + 1] = {0};
   memcpy(set, sets[atoi(argv[optind]) % NSETS], sizeof sets[0]);
   unsigned n = 0;
   while (set[n].bytes)
      n++;
   const unsigned nc = n;
   if (stencil && !(cmp && samples > 1))
      set[n++] = (struct format){stencil, "stencil", 1, '8', 0};
   if (cmp)
      return compare(set, argv[optind + 1], argv[optind + 2]);

   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   const bool depth = set[0].kind == 'z';
   const int which = atoi(argv[optind]) % NSETS;
   const bool is_uint = which >= 12 && which < 15, is_sint = which >= 15;
#define ASPECT(t)                                                              \
   (t == nc ? VK_IMAGE_ASPECT_STENCIL_BIT                                      \
    : depth ? VK_IMAGE_ASPECT_DEPTH_BIT                                        \
            : VK_IMAGE_ASPECT_COLOR_BIT)

   VkImage img[MAX + 1];
   VkImageView views[MAX + 1];
   VkAttachmentDescription att[2 * MAX + 2];
   VkAttachmentReference ref[MAX + 1], res[MAX];
   VkPipelineColorBlendAttachmentState cb[MAX];
   VkDeviceSize size = 0, offset[MAX + 1];
   for (unsigned t = 0; t < n; t++) {
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = set[t].f,
         .extent = {W << level, H << level, 1},
         .mipLevels = level ? level + 2 : 1,
         .arrayLayers = layer ? layer + 2 : 1,
         .samples = samples,
         .tiling = linear ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL,
         .usage = (blit && t < nc ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : 0) |
                  (depth || t == nc ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                          : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
      VK(vkCreateImage(v.dev, &ici, NULL, &img[t]));
      VkMemoryRequirements req;
      vkGetImageMemoryRequirements(v.dev, img[t], &req);
      VK(vkBindImageMemory(v.dev, img[t], vk_alloc(&v, req, 0), 0));
      VkImageViewCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
         .image = img[t],
         .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = set[t].f,
         .subresourceRange = {ASPECT(t) | (stencil && t == nc &&
                                             stencil != VK_FORMAT_S8_UINT
                                          ? VK_IMAGE_ASPECT_DEPTH_BIT
                                          : 0),
                              level, 1, layer, 1}};
      VK(vkCreateImageView(v.dev, &ci, NULL, &views[t]));
      offset[t] = size;
      size += (W * H * set[t].bytes + 15) & ~15;
   }

   VkImage resolved[MAX + 1];
   VkImageView all[2 * MAX + 2];
   memcpy(all, views, sizeof views);
   for (unsigned t = 0; t < nc && resolve_pass; t++) {
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = set[t].f,
         .extent = {W, H, 1},
         .mipLevels = 1,
         .arrayLayers = 1,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
      VK(vkCreateImage(v.dev, &ici, NULL, &resolved[t]));
      VkMemoryRequirements req;
      vkGetImageMemoryRequirements(v.dev, resolved[t], &req);
      VK(vkBindImageMemory(v.dev, resolved[t], vk_alloc(&v, req, 0), 0));
      VkImageViewCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
         .image = resolved[t],
         .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = set[t].f,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      VK(vkCreateImageView(v.dev, &ci, NULL, &all[n + t]));
   }

   VkRenderPass pass[2];
   VkPipeline pipe[2];
   VkFramebuffer fb;
   VkPipelineLayout layout;
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
   VK(vkCreatePipelineLayout(v.dev, &lci, NULL, &layout));
   VkShaderModule mod[2];
   for (unsigned i = 0; i < 2; i++) {
      VkShaderModuleCreateInfo mci = {
         .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
         .codeSize = !i        ? sizeof vs
                     : is_uint ? sizeof fs_uint
                     : is_sint ? sizeof fs_sint
                               : sizeof fs,
         .pCode = !i ? vs : is_uint ? fs_uint : is_sint ? fs_sint : fs};
      VK(vkCreateShaderModule(v.dev, &mci, NULL, &mod[i]));
   }
   for (unsigned p = 0; p < 2; p++) {
      for (unsigned t = 0; t < n; t++) {
         att[t] = (VkAttachmentDescription){
            .format = set[t].f,
            .samples = samples,
            .loadOp = p && t % 2 == 0 ? VK_ATTACHMENT_LOAD_OP_LOAD
                                      : VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = p ? VK_ATTACHMENT_LOAD_OP_LOAD
                               : VK_ATTACHMENT_LOAD_OP_CLEAR,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE,
            .initialLayout = p ? VK_IMAGE_LAYOUT_GENERAL
                               : VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
         ref[t] = (VkAttachmentReference){
            hole && p && t == 1 && t != nc ? VK_ATTACHMENT_UNUSED : t,
            VK_IMAGE_LAYOUT_GENERAL};
         cb[t] = (VkPipelineColorBlendAttachmentState){
            .blendEnable = p && !is_uint && !is_sint,
            .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
            .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
            .colorWriteMask = 0xf};
      }
      for (unsigned t = 0; t < nc && resolve_pass; t++) {
         att[n + t] = (VkAttachmentDescription){
            .format = set[t].f,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
         res[t] = (VkAttachmentReference){n + t, VK_IMAGE_LAYOUT_GENERAL};
      }
      VkSubpassDescription sub = {
         .pResolveAttachments = resolve_pass ? res : NULL,
         .colorAttachmentCount = depth ? 0 : nc,
         .pColorAttachments = ref,
         .pDepthStencilAttachment = stencil ? &ref[nc] : depth ? ref : NULL};
      const VkPipelineStageFlags stages =
         VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
      const VkAccessFlags writes =
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      const VkAccessFlags access =
         writes | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
         VK_ACCESS_TRANSFER_READ_BIT;
      VkSubpassDependency dep[2] = {
         {VK_SUBPASS_EXTERNAL, 0, stages, stages,
          writes, access},
         {0, VK_SUBPASS_EXTERNAL, stages, stages,
          writes, access}};
      VkRenderPassCreateInfo rci = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
         .attachmentCount = resolve_pass ? n + nc : n,
         .pAttachments = att,
         .subpassCount = 1,
         .pSubpasses = &sub,
         .dependencyCount = 2,
         .pDependencies = dep};
      VK(vkCreateRenderPass(v.dev, &rci, NULL, &pass[p]));

      VkPipelineShaderStageCreateInfo st[2] = {
         {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
          VK_SHADER_STAGE_VERTEX_BIT, mod[0], "main"},
         {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
          VK_SHADER_STAGE_FRAGMENT_BIT, mod[1], "main"}};
      VkPipelineVertexInputStateCreateInfo vi = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
      VkPipelineInputAssemblyStateCreateInfo ia = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
         .topology = topology};
      VkViewport vp = {0, 0, W, H, 0, 1};
      VkRect2D sc = {{0, 0}, {W, H}};
      if (part && p)
         sc = (VkRect2D){{37, 21}, {101, 66}};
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
         .rasterizationSamples = samples};
      VkPipelineColorBlendStateCreateInfo bs = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
         .attachmentCount = depth ? 0 : nc,
         .pAttachments = cb};
      VkPipelineDepthStencilStateCreateInfo ds = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
         .depthTestEnable = depth,
         .depthWriteEnable = depth,
         .depthCompareOp = VK_COMPARE_OP_LESS,
         .stencilTestEnable = stencil != 0,
         .front = {VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_CLAMP,
                   VK_STENCIL_OP_ZERO,
                   p ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_ALWAYS, 0x7f, 0xff,
                   0x82}};
      ds.back = ds.front;
      VkGraphicsPipelineCreateInfo pci = {
         .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
         .stageCount = depth ? 1 : 2,
         .pStages = st,
         .pVertexInputState = &vi,
         .pInputAssemblyState = &ia,
         .pViewportState = &vps,
         .pRasterizationState = &rs,
         .pMultisampleState = &ms,
         .pDepthStencilState = &ds,
         .pColorBlendState = &bs,
         .layout = layout,
         .renderPass = pass[p]};
      VK(vkCreateGraphicsPipelines(v.dev, 0, 1, &pci, NULL, &pipe[p]));
   }
   VkFramebufferCreateInfo fci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = pass[0],
      .attachmentCount = resolve_pass ? n + nc : n,
      .pAttachments = all,
      .width = W,
      .height = H,
      .layers = 1};
   VK(vkCreateFramebuffer(v.dev, &fci, NULL, &fb));

   struct buf buf = vk_buffer(&v, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   VkCommandBuffer cmd = vk_begin(&v);
   VkClearValue clear[MAX + 1] = {{{{0.2f, 0.4f, 0.6f, 1.0f}}},
                              {{{0.9f, 0.1f, 0.3f, 0.5f}}},
                              {{{0.7f, 0.05f, 0.5f, 0.3f}}},
                              {{{0.35f, 0.2f, 0.1f, 0.0f}}}};
   if (stencil)
      clear[nc].depthStencil = (VkClearDepthStencilValue){0.5f, 1};
   for (unsigned t = 0; t < MAX && (is_uint || is_sint); t++)
      for (unsigned c = 0; c < 4; c++)
         clear[t].color.int32[c] = is_sint ? (int)(t * 7 + c) - 9 : t * 7 + c;
   if (depth)
      clear[0].depthStencil = (VkClearDepthStencilValue){0.6f, 0};
   for (unsigned p = 0; p < 2; p++) {
      VkRenderPassBeginInfo rbi = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
         .renderPass = pass[p],
         .framebuffer = fb,
         .renderArea = {{0, 0}, {W, H}},
         .clearValueCount = n,
         .pClearValues = clear};
      if (part && p)
         rbi.renderArea = (VkRect2D){{37, 21}, {101, 66}};
      vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe[p]);
      vkCmdDraw(cmd, 3, 1, 0, p);
      vkCmdEndRenderPass(cmd);
   }
   for (unsigned t = 0; t < nc && (blit || (samples > 1 && !resolve_pass)); t++) {
      VkFormatProperties props;
      vkGetPhysicalDeviceFormatProperties(v.pdev, set[t].f, &props);
      VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = set[t].f,
         .extent = {W << level, H << level, 1},
         .mipLevels = level ? level + 2 : 1,
         .arrayLayers = layer ? layer + 2 : 1,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
      VkImage dst;
      VK(vkCreateImage(v.dev, &ici, NULL, &dst));
      VkMemoryRequirements req;
      vkGetImageMemoryRequirements(v.dev, dst, &req);
      VK(vkBindImageMemory(v.dev, dst, vk_alloc(&v, req, 0), 0));
      VkImageMemoryBarrier mb = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = dst,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                              VK_REMAINING_MIP_LEVELS, 0,
                              VK_REMAINING_ARRAY_LAYERS}};
      const VkPipelineStageFlags transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
      vkCmdPipelineBarrier(cmd, transfer, transfer, 0, 0, NULL, 0, NULL, 1, &mb);
      vkCmdClearColorImage(cmd, dst, VK_IMAGE_LAYOUT_GENERAL, &clear[1].color, 1,
                           &mb.subresourceRange);
      mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      mb.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
      vkCmdPipelineBarrier(cmd, transfer, transfer, 0, 0, NULL, 0, NULL, 1, &mb);
      const uint32_t first = layer ? layer - 1 : 0, layers = layer ? 3 : 1;
      VkImageBlit b = {
         .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, first, layers},
         .srcOffsets = {{W, 0, 0}, {0, H, 1}},
         .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, first, layers},
         .dstOffsets = {{17, 9, 0}, {17 + W / 2 + 12, 9 + H / 2 + 4, 1}}};
      /* The sizes are chosen so that no sample lies between two texels. */
      const bool filter = props.optimalTilingFeatures &
                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
      VkImageResolve rs = {
         .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .extent = {W, H, 1}};
      if (samples > 1)
         vkCmdResolveImage(cmd, img[t], VK_IMAGE_LAYOUT_GENERAL, dst,
                           VK_IMAGE_LAYOUT_GENERAL, 1, &rs);
      else
         vkCmdBlitImage(cmd, img[t], VK_IMAGE_LAYOUT_GENERAL, dst,
                     VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                     filter && set[t].kind != 'f' ? VK_FILTER_LINEAR
                                                  : VK_FILTER_NEAREST);
      mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      vkCmdPipelineBarrier(cmd, transfer, transfer, 0, 0, NULL, 0, NULL, 1, &mb);
      img[t] = dst;
   }
   for (unsigned t = 0; t < nc && resolve_pass; t++)
      img[t] = resolved[t];
   if (samples > 1)
      n = nc;
   for (unsigned t = 0; t < n; t++) {
      VkBufferImageCopy r = {
         .bufferOffset = offset[t],
         .imageSubresource = {ASPECT(t), level, layer, 1},
         .imageExtent = {W, H, 1}};
      vkCmdCopyImageToBuffer(cmd, img[t], VK_IMAGE_LAYOUT_GENERAL, buf.buf, 1, &r);
   }
   vk_run(&v, cmd);

   FILE *out = fopen(argv[optind + 1], "wb");
   for (unsigned t = 0; t < n; t++)
      fwrite((char *)buf.map + offset[t], set[t].bytes, W * H, out);
   fclose(out);
   printf("PASS vkmrt\n");
   return 0;
}
