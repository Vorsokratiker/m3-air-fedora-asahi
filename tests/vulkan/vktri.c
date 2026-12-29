/* Render one triangle into a 256x256 RGBA8 image without a window, read it
 * back and write a PPM.
 *
 *   vktri [-l] [-i] [-z] [-s] [-b N] [-G] [-t|-T] [-c] [-d DRAWS] [-n ROUNDS] [OUT.ppm]
 *
 *   -l  linear image, read through a mapping (no image-to-buffer copy)
 *   -i  indexed draw
 *   -z  D32 depth buffer and a second, hidden triangle behind the first
 *   -t  draw with textures instead (linear images, written by the CPU)
 *   -T  like -t, but tiled images filled with buffer copies
 *   -b  N: blend state N, see blends[]; the picture is drawn over the clear
 *       colour, with -d several times
 *   -G  sRGB target
 *   -s  D16 instead of D32 depth
 *   -c  only clear, draw nothing
 *   -d  draw everything so often in one render pass
 *   -n  repeat; every round must give the same image as the first */
#include <stdbool.h>
#include <unistd.h>
#include "vkutil.h"
static const uint32_t vs[] =
#include "tri.vert.h"
   ;
static const uint32_t fs[] =
#include "tri.frag.h"
   ;

static const uint32_t tex_vs[] =
#include "tex.vert.h"
   ;
static const uint32_t tex_fs[] =
#include "tex.frag.h"
   ;

#define W 256
#define H 256

static const float verts[] = {
   /* x, y, r, g, b */
   0.0f, -0.8f, 1, 0, 0, /**/ 0.8f, 0.8f, 0, 1, 0, /**/ -0.8f, 0.8f, 0, 0, 1,
};

static VkImage
image(struct vk *v, uint32_t w, uint32_t h, VkFormat fmt, VkImageTiling tiling, VkImageUsageFlags usage,
      VkMemoryPropertyFlags flags, VkDeviceMemory *mem)
{
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = fmt,
                            .extent = {w, h, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = tiling,
                            .usage = usage,
                            .initialLayout =
                               usage == VK_IMAGE_USAGE_SAMPLED_BIT
                                  ? VK_IMAGE_LAYOUT_PREINITIALIZED
                                  : VK_IMAGE_LAYOUT_UNDEFINED};
   VkImage img;
   VK(vkCreateImage(v->dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, img, &req);
   *mem = vk_alloc(v, req, flags);
   VK(vkBindImageMemory(v->dev, img, *mem, 0));
   return img;
}

static VkImageView
view(struct vk *v, VkImage img, VkFormat fmt, VkImageAspectFlags aspect)
{
   VkImageViewCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                               .image = img,
                               .viewType = VK_IMAGE_VIEW_TYPE_2D,
                               .format = fmt,
                               .subresourceRange = {aspect, 0, 1, 0, 1}};
   VkImageView iv;
   VK(vkCreateImageView(v->dev, &ci, NULL, &iv));
   return iv;
}

#define F(x) VK_BLEND_FACTOR_##x
static const struct {
   VkPipelineColorBlendAttachmentState att;
   int logic; /* VkLogicOp + 1 */
} blends[] = {
   {{.colorWriteMask = 0xf}},
   /* alpha */
   {{1, F(CONSTANT_ALPHA), F(ONE_MINUS_CONSTANT_ALPHA), VK_BLEND_OP_ADD, F(ONE),
     F(ZERO), VK_BLEND_OP_ADD, 0xf}},
   /* additive */
   {{1, F(CONSTANT_COLOR), F(ONE), VK_BLEND_OP_ADD, F(ONE), F(ONE),
     VK_BLEND_OP_ADD, 0xf}},
   {{1, F(DST_COLOR), F(ZERO), VK_BLEND_OP_ADD, F(DST_ALPHA), F(ZERO),
     VK_BLEND_OP_ADD, 0xf}},
   {{1, F(ONE), F(ONE), VK_BLEND_OP_REVERSE_SUBTRACT, F(ZERO), F(ONE),
     VK_BLEND_OP_ADD, 0xf}},
   {{1, F(ONE), F(ONE), VK_BLEND_OP_MAX, F(ONE), F(ONE), VK_BLEND_OP_MIN, 0xf}},
   /* green and alpha only */
   {{.colorWriteMask = 0xa}},
   {{.colorWriteMask = 0}},
   {{.colorWriteMask = 0xf}, 1 + VK_LOGIC_OP_XOR},
   {{1, F(SRC_ALPHA), F(ONE_MINUS_SRC_ALPHA), VK_BLEND_OP_ADD, F(ONE),
     F(ONE_MINUS_SRC_ALPHA), VK_BLEND_OP_ADD, 0x5}},
};
#undef F
#define NBLENDS (int)(sizeof blends / sizeof *blends)

/* Three textures and samplers in two sets, for tex.vert and tex.frag. */
struct textures {
   VkImage img[3];
   VkDeviceMemory mem[3];
   VkImageView view[3];
   VkSampler smp[3];
   VkDescriptorSetLayout layout[2];
   VkDescriptorPool pool;
   VkDescriptorSet set[2];
};

static void
textures_init(struct vk *v, struct textures *t, bool tiled)
{
   static const struct {
      uint32_t w, h;
      VkFormat fmt;
   } desc[3] = {{5, 3, VK_FORMAT_R8G8B8A8_UNORM},
                {16, 16, VK_FORMAT_R8G8B8A8_SRGB},
                {33, 7, VK_FORMAT_B8G8R8A8_UNORM}};
   struct buf staging[3];
   for (int i = 0; i < 3; i++) {
      t->img[i] = image(v, desc[i].w, desc[i].h, desc[i].fmt,
                        tiled ? VK_IMAGE_TILING_OPTIMAL : VK_IMAGE_TILING_LINEAR,
                        VK_IMAGE_USAGE_SAMPLED_BIT |
                           (tiled ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : 0),
                        tiled ? 0 : VK_HOST, &t->mem[i]);
      t->view[i] = view(v, t->img[i], desc[i].fmt, VK_IMAGE_ASPECT_COLOR_BIT);
      VkSubresourceLayout lay = {.rowPitch = desc[i].w * 4};
      uint8_t *map;
      if (tiled) {
         staging[i] = vk_buffer(v, desc[i].w * desc[i].h * 4,
                                VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
         map = staging[i].map;
      } else {
         vkGetImageSubresourceLayout(
            v->dev, t->img[i],
            &(VkImageSubresource){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0}, &lay);
         VK(vkMapMemory(v->dev, t->mem[i], 0, VK_WHOLE_SIZE, 0, (void **)&map));
      }
      for (uint32_t y = 0; y < desc[i].h; y++)
         for (uint32_t x = 0; x < desc[i].w; x++) {
            uint8_t *p = map + lay.offset + y * lay.rowPitch + x * 4;
            p[0] = 255 * x / (desc[i].w - 1);
            p[1] = 255 * y / (desc[i].h - 1);
            p[2] = (x + y) & 1 ? 230 : 25;
            p[3] = 255;
         }
      if (!tiled)
         vkUnmapMemory(v->dev, t->mem[i]);

      const VkFilter filter = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
      const VkSamplerAddressMode mode =
         i == 0   ? VK_SAMPLER_ADDRESS_MODE_REPEAT
         : i == 1 ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
                  : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
      VkSamplerCreateInfo sci = {
         .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
         .magFilter = filter,
         .minFilter = filter,
         .addressModeU = mode,
         .addressModeV = mode,
         .addressModeW = mode,
         .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
      VK(vkCreateSampler(v->dev, &sci, NULL, &t->smp[i]));
   }

   const VkDescriptorSetLayoutBinding b0 = {
      0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2,
      VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
   /* The sampler is part of the layout. */
   const VkDescriptorSetLayoutBinding b1[2] = {
      {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
       NULL},
      {3, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
       &t->smp[2]}};
   for (int i = 0; i < 2; i++) {
      VkDescriptorSetLayoutCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
         .bindingCount = 1 + i,
         .pBindings = i ? b1 : &b0};
      VK(vkCreateDescriptorSetLayout(v->dev, &ci, NULL, &t->layout[i]));
   }
   const VkDescriptorPoolSize sizes[3] = {
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
      {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
      {VK_DESCRIPTOR_TYPE_SAMPLER, 1}};
   VkDescriptorPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 2,
      .poolSizeCount = 3,
      .pPoolSizes = sizes};
   VK(vkCreateDescriptorPool(v->dev, &pci, NULL, &t->pool));
   VkDescriptorSetAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = t->pool,
      .descriptorSetCount = 2,
      .pSetLayouts = t->layout};
   VK(vkAllocateDescriptorSets(v->dev, &ai, t->set));

   VkDescriptorImageInfo ii[3];
   for (int i = 0; i < 3; i++)
      ii[i] = (VkDescriptorImageInfo){t->smp[i], t->view[i],
                                      VK_IMAGE_LAYOUT_GENERAL};
   VkWriteDescriptorSet w[2] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = t->set[0],
       .descriptorCount = 2,
       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
       .pImageInfo = ii},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = t->set[1],
       .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
       .pImageInfo = &ii[2]}};
   vkUpdateDescriptorSets(v->dev, 2, w, 0, NULL);

   VkCommandBuffer cmd = vk_begin(v);
   VkImageMemoryBarrier mb[3];
   for (int i = 0; i < 3; i++)
      mb[i] = (VkImageMemoryBarrier){
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
         .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
         .oldLayout = tiled ? VK_IMAGE_LAYOUT_UNDEFINED
                            : VK_IMAGE_LAYOUT_PREINITIALIZED,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = t->img[i],
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT,
                        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                        0, 0, NULL, 0,
                        NULL, 3, mb);
   for (int i = 0; i < 3 && tiled; i++) {
      VkBufferImageCopy c = {
         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .imageExtent = {desc[i].w, desc[i].h, 1}};
      vkCmdCopyBufferToImage(cmd, staging[i].buf, t->img[i],
                             VK_IMAGE_LAYOUT_GENERAL, 1, &c);
   }
   vk_run(v, cmd);
   for (int i = 0; i < 3 && tiled; i++)
      vk_buffer_free(v, &staging[i]);
}

static void
textures_free(struct vk *v, struct textures *t)
{
   vkDestroyDescriptorPool(v->dev, t->pool, NULL);
   for (int i = 0; i < 2; i++)
      vkDestroyDescriptorSetLayout(v->dev, t->layout[i], NULL);
   for (int i = 0; i < 3; i++) {
      vkDestroySampler(v->dev, t->smp[i], NULL);
      vkDestroyImageView(v->dev, t->view[i], NULL);
      vkDestroyImage(v->dev, t->img[i], NULL);
      vkFreeMemory(v->dev, t->mem[i], NULL);
   }
}

int
main(int argc, char **argv)
{
   bool linear = false, indexed = false, depth = false, empty = false,
        textured = false, staged = false, d16 = false, srgb = false;
   int rounds = 1, draws = 1, blend = 0, opt;
   while ((opt = getopt(argc, argv, "liztTsGb:cd:n:")) != -1) {
      switch (opt) {
      case 'l': linear = true; break;
      case 'i': indexed = true; break;
      case 'z': depth = true; break;
      case 't': textured = true; break;
      case 'T': textured = staged = true; break;
      case 's': depth = d16 = true; break;
      case 'c': empty = true; break;
      case 'G': srgb = true; break;
      case 'b': blend = atoi(optarg) % NBLENDS; break;
      case 'd': draws = atoi(optarg); break;
      case 'n': rounds = atoi(optarg); break;
      default: return 1;
      }
   }
   const char *path = optind < argc ? argv[optind] : NULL;
   const VkFormat cf = srgb ? VK_FORMAT_R8G8B8A8_SRGB
                            : VK_FORMAT_R8G8B8A8_UNORM, 
                  zf = d16 ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT;

   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   VkDeviceMemory cmem, zmem = VK_NULL_HANDLE;
   VkImage cimg = image(
      &v, W, H, cf, linear ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
         (linear ? 0 : VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
      linear ? VK_HOST : 0, &cmem);
   VkImageView views[2] = {view(&v, cimg, cf, VK_IMAGE_ASPECT_COLOR_BIT)};
   VkImage zimg = VK_NULL_HANDLE;
   if (depth) {
      zimg = image(&v, W, H, zf, VK_IMAGE_TILING_OPTIMAL,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &zmem);
      views[1] = view(&v, zimg, zf, VK_IMAGE_ASPECT_DEPTH_BIT);
   }

   const VkImageLayout last = linear ? VK_IMAGE_LAYOUT_GENERAL
                                     : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   VkAttachmentDescription att[2] = {
      {.format = cf,
       .samples = 1,
       .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
       .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
       .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
       .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
       .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
       .finalLayout = last},
      {.format = zf,
       .samples = 1,
       .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
       .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
       .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
       .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
       .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
       .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
   VkAttachmentReference cref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkAttachmentReference zref = {
      1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
   VkSubpassDescription sub = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1,
      .pColorAttachments = &cref,
      .pDepthStencilAttachment = depth ? &zref : NULL};
   VkSubpassDependency dep = {
      .srcSubpass = 0,
      .dstSubpass = VK_SUBPASS_EXTERNAL,
      .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      .dstStageMask =
         linear ? VK_PIPELINE_STAGE_HOST_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,
      .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask =
         linear ? VK_ACCESS_HOST_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT};
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1 + depth,
      .pAttachments = att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass rp;
   VK(vkCreateRenderPass(v.dev, &rpci, NULL, &rp));
   VkFramebufferCreateInfo fbci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = rp,
      .attachmentCount = 1 + depth,
      .pAttachments = views,
      .width = W,
      .height = H,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v.dev, &fbci, NULL, &fb));

   struct buf vb =
      vk_buffer(&v, sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   memcpy(vb.map, verts, sizeof verts);
   struct buf ib = vk_buffer(&v, 8, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   memcpy(ib.map, (uint16_t[]){0, 1, 2, 0}, 8);

   struct textures tex;
   if (textured)
      textures_init(&v, &tex, staged);
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = textured ? 2 : 0,
      .pSetLayouts = tex.layout};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkShaderModule vm = textured ? vk_shader(&v, tex_vs, sizeof tex_vs)
                                : vk_shader(&v, vs, sizeof vs);
   VkShaderModule fm = textured ? vk_shader(&v, tex_fs, sizeof tex_fs)
                                : vk_shader(&v, fs, sizeof fs);
   VkPipelineShaderStageCreateInfo stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_VERTEX_BIT,
       .module = vm,
       .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
       .module = fm,
       .pName = "main"}};
   VkVertexInputBindingDescription vbd = {0, 20, VK_VERTEX_INPUT_RATE_VERTEX};
   VkVertexInputAttributeDescription vad[2] = {
      {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 8}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
      .vertexBindingDescriptionCount = 1,
      .pVertexBindingDescriptions = &vbd,
      .vertexAttributeDescriptionCount = 2,
      .pVertexAttributeDescriptions = vad};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkRect2D sc = {{0, 0}, {W, H}};
   VkPipelineViewportStateCreateInfo vp = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .scissorCount = 1};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL,
      .cullMode = VK_CULL_MODE_NONE,
      .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = 1};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = depth,
      .depthWriteEnable = depth,
      .depthCompareOp = VK_COMPARE_OP_LESS};
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .logicOpEnable = blends[blend].logic != 0,
      .logicOp = blends[blend].logic ? blends[blend].logic - 1 : 0,
      .attachmentCount = 1,
      .pAttachments = &blends[blend].att,
      .blendConstants = {0.5f, 0.25f, 0.125f, 0.3f}};
   VkDynamicState dyns[] = {VK_DYNAMIC_STATE_VIEWPORT,
                            VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineDynamicStateCreateInfo dy = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 2,
      .pDynamicStates = dyns};
   VkGraphicsPipelineCreateInfo gp = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vp,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pDepthStencilState = &ds,
      .pColorBlendState = &cb,
      .pDynamicState = &dy,
      .layout = pl,
      .renderPass = rp};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v.dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe));

   struct buf rb = {0};
   const uint8_t *pixels;
   size_t stride = W * 4;
   if (linear) {
      VkImageSubresource sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
      VkSubresourceLayout lay;
      vkGetImageSubresourceLayout(v.dev, cimg, &sr, &lay);
      void *map;
      VK(vkMapMemory(v.dev, cmem, 0, VK_WHOLE_SIZE, 0, &map));
      pixels = (uint8_t *)map + lay.offset;
      stride = lay.rowPitch;
   } else {
      rb = vk_buffer(&v, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      pixels = rb.map;
   }

   uint8_t *img = malloc(W * H * 3), *first = malloc(W * H * 3);
   bool bad = false;
   for (int r = 0; r < rounds && !bad; r++) {
      if (!linear)
         memset(rb.map, 0xee, W * H * 4);
      VkCommandBuffer cmd = vk_begin(&v);
      VkClearValue clear[2] = {{.color = {{0.2f, 0.4f, 0.6f, 1.0f}}},
                               {.depthStencil = {1.0f, 0}}};
      VkRenderPassBeginInfo bi = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
         .renderPass = rp,
         .framebuffer = fb,
         .renderArea = sc,
         .clearValueCount = 1 + depth,
         .pClearValues = clear};
      vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
      if (textured)
         vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 2,
                                 tex.set, 0, NULL);
      vkCmdBindVertexBuffers(cmd, 0, 1, &vb.buf, &(VkDeviceSize){0});
      vkCmdBindIndexBuffer(cmd, ib.buf, 0, VK_INDEX_TYPE_UINT16);
      vkCmdSetScissor(cmd, 0, 1, &sc);
      for (int i = 0; i < draws * (1 + depth) && !empty; i++) {
         int d = i % (1 + depth);
         /* The second draw is half as wide and lies behind the first. */
         VkViewport vpt = {0, 0, d ? W / 2 : W, H, 0.4f * d, 0.5f + 0.4f * d};
         vkCmdSetViewport(cmd, 0, 1, &vpt);
         if (indexed)
            vkCmdDrawIndexed(cmd, 3, 1, 0, 0, 0);
         else
            vkCmdDraw(cmd, 3, 1, 0, 0);
      }
      vkCmdEndRenderPass(cmd);
      if (!linear) {
         VkBufferImageCopy c = {
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {W, H, 1}};
         vkCmdCopyImageToBuffer(cmd, cimg, last, rb.buf, 1, &c);
      }
      VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0,
                           NULL);
      vk_run(&v, cmd);

      for (int y = 0; y < H; y++)
         for (int x = 0; x < W; x++)
            memcpy(&img[(y * W + x) * 3], &pixels[y * stride + x * 4], 3);
      if (r == 0) {
         memcpy(first, img, W * H * 3);
      } else if (memcmp(first, img, W * H * 3)) {
         printf("round %d differs from round 0\n", r);
         bad = true;
      }
   }

   /* Corner = clear colour 51,102,153; centre = inside the triangle. */
   const uint8_t *a = img, *b = &img[(H / 2 * W + W / 2) * 3];
   if (textured || blend || srgb) {
      /* compare the picture with another driver's */
   } else if (abs(a[0] - 51) > 1 || abs(a[1] - 102) > 1 || abs(a[2] - 153) > 1) {
      printf("corner is %u,%u,%u, expected the clear colour 51,102,153\n",
             a[0], a[1], a[2]);
      bad = true;
   }
   if (textured || blend || srgb) {
   } else if (empty ? memcmp(a, b, 3) != 0 : abs(b[0] + b[1] + b[2] - 255) > 3) {
      printf("centre is %u,%u,%u, expected %s\n", b[0], b[1], b[2],
             empty ? "the clear colour" : "a sum of 255");
      bad = true;
   }
   if (path) {
      FILE *f = fopen(path, "wb");
      if (!f) {
         perror(path);
         return 1;
      }
      fprintf(f, "P6\n%d %d\n255\n", W, H);
      fwrite(img, 3, W * H, f);
      fclose(f);
   }

   if (textured)
      textures_free(&v, &tex);
   free(img);
   free(first);
   vkDestroyPipeline(v.dev, pipe, NULL);
   vkDestroyShaderModule(v.dev, vm, NULL);
   vkDestroyShaderModule(v.dev, fm, NULL);
   vkDestroyPipelineLayout(v.dev, pl, NULL);
   vkDestroyFramebuffer(v.dev, fb, NULL);
   vkDestroyRenderPass(v.dev, rp, NULL);
   for (int i = 0; i < 1 + depth; i++)
      vkDestroyImageView(v.dev, views[i], NULL);
   vkDestroyImage(v.dev, cimg, NULL);
   vkFreeMemory(v.dev, cmem, NULL);
   if (depth) {
      vkDestroyImage(v.dev, zimg, NULL);
      vkFreeMemory(v.dev, zmem, NULL);
   }
   if (!linear)
      vk_buffer_free(&v, &rb);
   vk_buffer_free(&v, &vb);
   vk_buffer_free(&v, &ib);
   vk_close(&v);
   printf("%s vktri\n", bad ? "FAIL" : "PASS");
   return bad;
}
