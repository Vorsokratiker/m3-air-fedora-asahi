/* A strip of 10 vertices whose vertex shader reads its data from a storage
 * buffer, step by step like the vertex shader that runs a geometry shader.
 *
 *   vkvert [MODE]    0 constants, 1 load, 2 instance index, 3 division,
 *                    4 remainder, 5 count of bits, 6 all, in another order
 *   vkvert MODE c    a compute shader writes the data right before
 */
#include <stdbool.h>
#include "vkutil.h"

static const uint32_t vs[] =
#include "vert.vert.h"
   ;
static const uint32_t cs[] =
#include "vert.comp.h"
   ;
static const uint32_t fs[] =
#include "vert.frag.h"
   ;

#define SIZE 256

static bool
run(struct vk *v, int mode, bool compute)
{
   const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = format,
                            .extent = {SIZE, SIZE, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = 1,
                            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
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
                              VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                              VK_ACCESS_TRANSFER_READ_BIT};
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
      .width = SIZE,
      .height = SIZE,
      .layers = 1};
   VkFramebuffer fb;
   VK(vkCreateFramebuffer(v->dev, &fci, NULL, &fb));

   VkDescriptorSetLayoutBinding b[1] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1,
      .pBindings = b};
   VkDescriptorSetLayout dl;
   VK(vkCreateDescriptorSetLayout(v->dev, &dci, NULL, &dl));
   VkPipelineLayoutCreateInfo lci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &dl};
   VkPipelineLayout layout;
   VK(vkCreatePipelineLayout(v->dev, &lci, NULL, &layout));
   VkDescriptorPoolSize sizes[1] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
   VkDescriptorPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 1,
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

   struct buf p = vk_buffer(v, 65536, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(p.map, 0, 65536);
   const uint32_t numbers[3] = {1, 1, 1};
   memcpy(p.map, numbers, sizeof(numbers));
   const float data[8] = {-0.9, -0.9, 0, 1, 1, 0, 1, 1};
   if (!compute)
      memcpy((char *)p.map + 16, data, sizeof(data));
   struct buf image = vk_buffer(v, SIZE * SIZE * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   VkDescriptorBufferInfo bi = {p.buf, 0, VK_WHOLE_SIZE};
   VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = set,
                             .descriptorCount = 1,
                             .descriptorType = b[0].descriptorType,
                             .pBufferInfo = &bi};
   vkUpdateDescriptorSets(v->dev, 1, &w, 0, NULL);
   VkSpecializationMapEntry me = {0, 0, 4};
   VkSpecializationInfo spec = {1, &me, 4, &mode};

   VkPipelineShaderStageCreateInfo st[2] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_VERTEX_BIT, vk_shader(v, vs, sizeof vs), "main", &spec},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
       VK_SHADER_STAGE_FRAGMENT_BIT, vk_shader(v, fs, sizeof fs), "main"}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
   VkViewport vp = {0, 0, SIZE, SIZE, 0, 1};
   VkRect2D sc = {{0, 0}, {SIZE, SIZE}};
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

   VkComputePipelineCreateInfo cci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
                VK_SHADER_STAGE_COMPUTE_BIT, vk_shader(v, cs, sizeof cs),
                "main"},
      .layout = layout};
   VkPipeline cpipe;
   VK(vkCreateComputePipelines(v->dev, 0, 1, &cci, NULL, &cpipe));

   VkCommandBuffer cmd = vk_begin(v);
   if (compute) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, cpipe);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0,
                              1, &set, 0, NULL);
      vkCmdDispatch(cmd, 1, 1, 1);
      VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                            VK_ACCESS_SHADER_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &mb, 0,
                           NULL, 0, NULL);
   }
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
   vkCmdDraw(cmd, 10, 1, 0, 0);
   vkCmdEndRenderPass(cmd);
   VkBufferImageCopy copy = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                             .imageExtent = {SIZE, SIZE, 1}};
   vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_GENERAL, image.buf, 1, &copy);
   vk_run(v, cmd);

   const uint32_t want = mode ? 0xffff00ff : 0xffffffff;
   unsigned good = 0;
   for (unsigned i = 0; i < SIZE * SIZE; i++)
      good += ((uint32_t *)image.map)[i] == want;
   const bool ok = good > SIZE * SIZE * 6 / 10 && good < SIZE * SIZE * 7 / 8;
   printf("%s mode %d%s: %u pixels\n", ok ? "PASS" : "FAIL", mode,
          compute ? " after compute" : "", good);
   return ok;
}

int
main(int argc, char **argv)
{
   struct vk v;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT, NULL, 0, NULL, 0);
   return !run(&v, argc > 1 ? atoi(argv[1]) : 0, argc > 2);
}

