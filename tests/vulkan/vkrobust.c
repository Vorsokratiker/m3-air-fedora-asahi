/* Accesses outside of what is bound: vertex, instance, uniform and storage
 * buffers. They must read zero and write nothing (robustBufferAccess2).
 *
 * Safe if the driver gets it wrong: each buffer is a small one in 64 KiB of
 * memory that is filled with ones, and no access leaves that memory.
 *
 *   vkrobust          bounds
 *   vkrobust null     null descriptors instead of the small buffers
 *   vkrobust index    the last indices are outside of the index buffer
 */
#include <stdbool.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "robust.vert.h"
   ;
static const uint32_t fs[] =
#include "none.frag.h"
   ;
#define SIZE 65536
#define INSTANCES 4
#define STEP 13 /* between the vertices, up to 63 * 13 = 819 */

struct small {
   struct buf whole;
   VkBuffer small;
};

/* `count` floats are the buffer, numbered from 1; ones behind it. */
static struct small
small_buffer(struct vk *v, VkDeviceSize size, VkBufferUsageFlags usage)
{
   struct small s = {vk_buffer(v, SIZE, usage)};
   VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                            .size = size,
                            .usage = usage};
   VK(vkCreateBuffer(v->dev, &ci, NULL, &s.small));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(v->dev, s.small, &req);
   VK(vkBindBufferMemory(v->dev, s.small, s.whole.mem, 0));
   float *f = s.whole.map;
   for (unsigned i = 0; i < SIZE / 4; i++)
      f[i] = i * 4 < size ? i + 1 : 1;
   return s;
}

static unsigned bad;

static void
expect(const char *what, unsigned vertex, unsigned instance, const float *got,
       float x, float y, float z, float w)
{
   if (got[0] == x && got[1] == y && got[2] == z && got[3] == w)
      return;
   if (bad++ < 12)
      printf("  %s, vertex %u, instance %u: %g %g %g %g instead of %g %g %g "
             "%g\n", what, vertex, instance, got[0], got[1], got[2], got[3], x,
             y, z, w);
}

static bool
run(struct vk *v, bool null, bool indexed, bool outside)
{
   const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = format,
                            .extent = {32, 32, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = 1,
                            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
   VkImage img;
   VK(vkCreateImage(v->dev, &ici, NULL, &img));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(v->dev, img, &req);
   VK(vkBindImageMemory(v->dev, img, vk_alloc(v, req, 0), 0));
   VkImageViewCreateInfo vci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   VkImageView view;
   VK(vkCreateImageView(v->dev, &vci, NULL, &view));
   VkAttachmentDescription att = {.format = format,
                                  .samples = 1,
                                  .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                  .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                  .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription sub = {.colorAttachmentCount = 1,
                               .pColorAttachments = &ref};
   VkSubpassDependency dep = {0,
                              VK_SUBPASS_EXTERNAL,
                              VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
                              VK_PIPELINE_STAGE_HOST_BIT,
                              VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_HOST_READ_BIT};
   VkRenderPassCreateInfo rci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass pass;
   VK(vkCreateRenderPass(v->dev, &rci, NULL, &pass));
   VkFramebufferCreateInfo fci = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = pass,
      .attachmentCount = 1,
      .pAttachments = &view,
      .width = 32,
      .height = 32,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v->dev, &fci, NULL, &fb));

   VkDescriptorSetLayoutBinding b[3] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
      {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
      {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT}};
   VkDescriptorSetLayoutCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 3,
      .pBindings = b};
   VkDescriptorSetLayout dl;
   VK(vkCreateDescriptorSetLayout(v->dev, &dci, NULL, &dl));
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &dl};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v->dev, &lci, NULL, &layout));
   VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
   VkDescriptorPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = sizes};
   VkDescriptorPool pool;
   VK(vkCreateDescriptorPool(v->dev, &pci, NULL, &pool));
   VkDescriptorSetAllocateInfo sai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &dl};
   VkDescriptorSet set;
   VK(vkAllocateDescriptorSets(v->dev, &sai, &set));

   /* a: 6 elements of 20 bytes, the 7th has only 12 bytes left at offset 4.
    * b in the same buffer: 7 elements fit. c: 2 of 4 instances. */
   struct small vb = small_buffer(v, 136, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   struct small ib = small_buffer(v, 8, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   struct small ub = small_buffer(v, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   struct small sb = small_buffer(v, 160, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   for (unsigned i = 0; i < SIZE / 4; i++)
      ((uint32_t *)ib.whole.map)[i] = i + 1;
   for (unsigned i = 0; i < SIZE / 20; i++)
      ((uint32_t *)vb.whole.map)[i * 5] = 0xffffffff; /* b */
   struct buf seen = vk_buffer(v, INSTANCES * 64 * 5 * 16,
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(seen.map, 0xaa, INSTANCES * 64 * 5 * 16);
   struct buf idx = vk_buffer(v, 64 * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   for (unsigned i = 0; i < 64; i++)
      ((uint32_t *)idx.map)[i] = i * STEP;
   /* 16 to 47, and fives behind them, which must not be seen. */
   struct small si = small_buffer(v, 128, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   for (unsigned i = 0; i < SIZE / 4; i++)
      ((uint32_t *)si.whole.map)[i] = i < 32 ? 16 + i : 5;

   VkDescriptorBufferInfo bi[3] = {
      {seen.buf, 0, VK_WHOLE_SIZE},
      {null ? VK_NULL_HANDLE : ub.small, 0, VK_WHOLE_SIZE},
      {null ? VK_NULL_HANDLE : sb.small, 0, VK_WHOLE_SIZE}};
   VkWriteDescriptorSet w[3];
   for (unsigned i = 0; i < 3; i++)
      w[i] = (VkWriteDescriptorSet){
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
         .dstSet = set,
         .dstBinding = i,
         .descriptorCount = 1,
         .descriptorType = b[i].descriptorType,
         .pBufferInfo = &bi[i]};
   vkUpdateDescriptorSets(v->dev, 3, w, 0, NULL);

   VkPipelineShaderStageCreateInfo st[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_VERTEX_BIT, vk_shader(v, vs, sizeof vs), "main"},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_FRAGMENT_BIT, vk_shader(v, fs, sizeof fs), "main"}};
   VkVertexInputBindingDescription vbd[2] = {
      {0, 20, VK_VERTEX_INPUT_RATE_VERTEX},
      {1, 4, VK_VERTEX_INPUT_RATE_INSTANCE}};
   VkVertexInputAttributeDescription vad[3] = {
      {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 4},
      {1, 0, VK_FORMAT_R8G8B8A8_UNORM, 0},
      {2, 1, VK_FORMAT_R32_UINT, 0}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
      .vertexBindingDescriptionCount = 2,
      .pVertexBindingDescriptions = vbd,
      .vertexAttributeDescriptionCount = 3,
      .pVertexAttributeDescriptions = vad};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST};
   VkViewport vp = {0, 0, 32, 32, 0, 1};
   VkRect2D sc = {{0, 0}, {32, 32}};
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
      .rasterizationSamples = 1};
   VkPipelineColorBlendAttachmentState cb = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo bs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cb};
   VkGraphicsPipelineCreateInfo gci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = st,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vps,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pColorBlendState = &bs,
      .layout = layout,
      .renderPass = pass};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v->dev, 0, 1, &gci, NULL, &pipe));

   VkCommandBuffer cmd = vk_begin(v);
   VkClearValue clear = {0};
   VkRenderPassBeginInfo rbi = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = pass,
      .framebuffer = fb,
      .renderArea = sc,
      .clearValueCount = 1,
      .pClearValues = &clear};
   vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                           &set, 0, NULL);
   VkBuffer vbs[2] = {null ? VK_NULL_HANDLE : vb.small,
                      null ? VK_NULL_HANDLE : ib.small};
   VkDeviceSize zero[2] = {0, 0};
   vkCmdBindVertexBuffers(cmd, 0, 2, vbs, zero);
   vkCmdBindIndexBuffer(cmd, outside ? si.small : idx.buf, 0, VK_INDEX_TYPE_UINT32);
   if (indexed)
      vkCmdDrawIndexed(cmd, 64, INSTANCES, 0, 0, 0);
   else
      vkCmdDraw(cmd, 64, INSTANCES, 0, 0);
   vkCmdEndRenderPass(cmd);
   vk_run(v, cmd);

   if (outside) {
      unsigned wrong = 0;
      for (unsigned i = 0; i < 64; i++) {
         const bool ran =
            ((uint32_t *)seen.map)[i * 5 * 4 + 11] != 0xaaaaaaaa;
         const bool should = i == 0 || (i >= 16 && i < 48);
         if (ran != should)
            printf("  vertex %u %s\n", i, ran ? "ran" : "is missing");
         wrong += ran != should;
      }
      printf("%s index: %u wrong\n", wrong ? "FAIL" : "PASS", wrong);
      return !wrong;
   }

   bad = 0;
   for (unsigned inst = 0; inst < INSTANCES; inst++) {
      for (unsigned i = 0; i < 64; i++) {
         const unsigned n = indexed ? i * STEP : i;
         const float *got =
            (float *)seen.map + (inst * 64 + n % 64) * 5 * 4;
         if (!null && n < 6)
            expect("float attribute", n, inst, got, n * 5 + 2, n * 5 + 3,
                   n * 5 + 4, n * 5 + 5);
         else
            expect("float attribute", n, inst, got, 0, 0, 0, 0);
         const float in = !null && n < 7;
         expect("byte attribute", n, inst, got + 4, in, in, in, in);
         expect("instance, length", n, inst, got + 8,
                !null && inst < 2 ? inst + 1 : 0, null ? 0 : 10, 0, 1);
         if (!null && n < 16)
            expect("uniform buffer", n, inst, got + 12, n * 4 + 1, n * 4 + 2,
                   n * 4 + 3, n * 4 + 4);
         else
            expect("uniform buffer", n, inst, got + 12, 0, 0, 0, 0);
         if (!null && n < 10)
            expect("storage buffer", n, inst, got + 16, n * 4 + 1, n * 4 + 2,
                   n * 4 + 3, n * 4 + 4);
         else
            expect("storage buffer", n, inst, got + 16, 0, 0, 0, 0);
      }
   }
   unsigned written = 0;
   for (unsigned i = 40; i < SIZE / 4; i++)
      written += ((float *)sb.whole.map)[i] != 1;
   printf("%s %s%s: %u wrong, %u words written outside\n",
          bad || written ? "FAIL" : "PASS", null ? "null" : "bounds",
          indexed ? ", indexed" : "", bad, written);
   return !bad && !written;
}

int
main(int argc, char **argv)
{
   const bool null = argc > 1 && !strcmp(argv[1], "null");
   const char *inst_ext = "VK_KHR_get_physical_device_properties2";
   const char *dev_ext = "VK_EXT_robustness2";
   const VkPhysicalDeviceRobustness2FeaturesEXT r2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,
      .robustBufferAccess2 = !null,
      .nullDescriptor = null};
   struct vk v;
   vk_device_next = &r2;
   vk_robust = !null;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT, &inst_ext, 1, &dev_ext, 1);
   if (argc > 1 && !strcmp(argv[1], "index"))
      return !run(&v, null, true, true);
   const bool plain = run(&v, null, false, false);
   return !(run(&v, null, true, false) && plain);
}
