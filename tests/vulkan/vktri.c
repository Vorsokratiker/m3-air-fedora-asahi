/* Render one triangle into a 256x256 RGBA8 image without a window, read it
 * back and write a PPM.
 *
 *   vktri [-l] [-i] [-z] [-n ROUNDS] [OUT.ppm]
 *
 *   -l  linear image, read through a mapping (no image-to-buffer copy)
 *   -i  indexed draw
 *   -z  D32 depth buffer and a second, hidden triangle behind the first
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

#define W 256
#define H 256

static const float verts[] = {
   /* x, y, r, g, b */
   0.0f, -0.8f, 1, 0, 0, /**/ 0.8f, 0.8f, 0, 1, 0, /**/ -0.8f, 0.8f, 0, 0, 1,
};

static VkImage
image(struct vk *v, VkFormat fmt, VkImageTiling tiling, VkImageUsageFlags usage,
      VkMemoryPropertyFlags flags, VkDeviceMemory *mem)
{
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = fmt,
                            .extent = {W, H, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = tiling,
                            .usage = usage};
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

int
main(int argc, char **argv)
{
   bool linear = false, indexed = false, depth = false;
   int rounds = 1, opt;
   while ((opt = getopt(argc, argv, "lizn:")) != -1) {
      switch (opt) {
      case 'l': linear = true; break;
      case 'i': indexed = true; break;
      case 'z': depth = true; break;
      case 'n': rounds = atoi(optarg); break;
      default: return 1;
      }
   }
   const char *path = optind < argc ? argv[optind] : NULL;
   const VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM, zf = VK_FORMAT_D32_SFLOAT;

   struct vk v;
   vk_open(&v, VK_QUEUE_GRAPHICS_BIT);

   VkDeviceMemory cmem, zmem = VK_NULL_HANDLE;
   VkImage cimg = image(
      &v, cf, linear ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
         (linear ? 0 : VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
      linear ? VK_HOST : 0, &cmem);
   VkImageView views[2] = {view(&v, cimg, cf, VK_IMAGE_ASPECT_COLOR_BIT)};
   VkImage zimg = VK_NULL_HANDLE;
   if (depth) {
      zimg = image(&v, zf, VK_IMAGE_TILING_OPTIMAL,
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

   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkShaderModule vm = vk_shader(&v, vs, sizeof vs);
   VkShaderModule fm = vk_shader(&v, fs, sizeof fs);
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
   VkPipelineColorBlendAttachmentState cba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cba};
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
      vkCmdBindVertexBuffers(cmd, 0, 1, &vb.buf, &(VkDeviceSize){0});
      vkCmdBindIndexBuffer(cmd, ib.buf, 0, VK_INDEX_TYPE_UINT16);
      vkCmdSetScissor(cmd, 0, 1, &sc);
      for (int d = 0; d < 1 + depth; d++) {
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
   if (abs(a[0] - 51) > 1 || abs(a[1] - 102) > 1 || abs(a[2] - 153) > 1) {
      printf("corner is %u,%u,%u, expected the clear colour 51,102,153\n",
             a[0], a[1], a[2]);
      bad = true;
   }
   if (abs(b[0] + b[1] + b[2] - 255) > 3) {
      printf("centre is %u,%u,%u, expected a sum of 255\n", b[0], b[1], b[2]);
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
