/* A triangle in a Wayland window, drawn into the swapchain images directly.
 *
 *   vkwin [-n FRAMES] [-r] [-m]
 *
 *   -n  frames to draw (default 600)
 *   -r  change the window size every 60 frames
 *   -m  present without waiting for the display (MAILBOX), if offered
 *
 * Runs until the frames are drawn or the window is closed. */
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <stdbool.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include "vkutil.h"
#include "xdg-shell.h"
static const uint32_t vs[] =
#include "tri.vert.h"
   ;
static const uint32_t fs[] =
#include "tri.frag.h"
   ;

static const float verts[] = {
   /* x, y, r, g, b */
   0.0f, -0.8f, 1, 0, 0, /**/ 0.8f, 0.8f, 0, 1, 0, /**/ -0.8f, 0.8f, 0, 0, 1,
};

#define MAX_IMAGES 8

static struct wl_compositor *compositor;
static struct xdg_wm_base *wm;
static bool configured, closed;
static uint32_t width = 640, height = 480;
static bool own_size;

static void
wm_ping(void *data, struct xdg_wm_base *b, uint32_t serial)
{
   xdg_wm_base_pong(b, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static void
reg_global(void *data, struct wl_registry *r, uint32_t name, const char *iface,
           uint32_t version)
{
   if (!strcmp(iface, wl_compositor_interface.name))
      compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
   else if (!strcmp(iface, xdg_wm_base_interface.name)) {
      wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
      xdg_wm_base_add_listener(wm, &wm_listener, NULL);
   }
}
static void
reg_remove(void *data, struct wl_registry *r, uint32_t name)
{
}
static const struct wl_registry_listener reg_listener = {reg_global,
                                                         reg_remove};

static void
surf_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   xdg_surface_ack_configure(s, serial);
   configured = true;
}
static const struct xdg_surface_listener surf_listener = {surf_configure};

static void
top_configure(void *data, struct xdg_toplevel *t, int32_t w, int32_t h,
              struct wl_array *states)
{
   if (w > 0 && h > 0 && !own_size) {
      width = w;
      height = h;
   }
}
static void
top_close(void *data, struct xdg_toplevel *t)
{
   closed = true;
}
static const struct xdg_toplevel_listener top_listener = {
   .configure = top_configure, .close = top_close};

struct chain {
   VkSwapchainKHR sc;
   uint32_t count, w, h;
   VkImageView views[MAX_IMAGES];
   VkFramebuffer fbs[MAX_IMAGES];
   VkSemaphore done[MAX_IMAGES];
};

static void
chain_free(struct vk *v, struct chain *c)
{
   for (uint32_t i = 0; i < c->count; i++) {
      vkDestroyFramebuffer(v->dev, c->fbs[i], NULL);
      vkDestroyImageView(v->dev, c->views[i], NULL);
      vkDestroySemaphore(v->dev, c->done[i], NULL);
   }
   vkDestroySwapchainKHR(v->dev, c->sc, NULL);
}

static void
chain_make(struct vk *v, struct chain *c, VkSurfaceKHR surf,
           VkSurfaceFormatKHR sf, VkPresentModeKHR mode, VkRenderPass rp)
{
   struct chain old = *c;
   VkSurfaceCapabilitiesKHR caps;
   VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v->pdev, surf, &caps));
   VkSwapchainCreateInfoKHR ci = {
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
      .surface = surf,
      .minImageCount = caps.minImageCount,
      .imageFormat = sf.format,
      .imageColorSpace = sf.colorSpace,
      .imageExtent = {width, height},
      .imageArrayLayers = 1,
      .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
      .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
      .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
      .presentMode = mode,
      .clipped = VK_TRUE,
      .oldSwapchain = old.sc};
   VK(vkCreateSwapchainKHR(v->dev, &ci, NULL, &c->sc));
   if (old.sc)
      chain_free(v, &old);
   c->w = width;
   c->h = height;
   c->count = MAX_IMAGES;
   VkImage img[MAX_IMAGES];
   VK(vkGetSwapchainImagesKHR(v->dev, c->sc, &c->count, img));
   for (uint32_t i = 0; i < c->count; i++) {
      VkImageViewCreateInfo vi = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
         .image = img[i],
         .viewType = VK_IMAGE_VIEW_TYPE_2D,
         .format = sf.format,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      VK(vkCreateImageView(v->dev, &vi, NULL, &c->views[i]));
      VkFramebufferCreateInfo fi = {
         .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
         .renderPass = rp,
         .attachmentCount = 1,
         .pAttachments = &c->views[i],
         .width = c->w,
         .height = c->h,
         .layers = 1};
      VK(vkCreateFramebuffer(v->dev, &fi, NULL, &c->fbs[i]));
      VkSemaphoreCreateInfo si = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      VK(vkCreateSemaphore(v->dev, &si, NULL, &c->done[i]));
   }
}

static double
now(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec + t.tv_nsec * 1e-9;
}

int
main(int argc, char **argv)
{
   int frames = 600, opt;
   bool resize = false, mailbox = false;
   while ((opt = getopt(argc, argv, "n:rm")) != -1) {
      switch (opt) {
      case 'n': frames = atoi(optarg); break;
      case 'r': resize = true; break;
      case 'm': mailbox = true; break;
      default: return 1;
      }
   }

   struct wl_display *dpy = wl_display_connect(NULL);
   if (!dpy)
      return fprintf(stderr, "no Wayland display\n"), 2;
   struct wl_registry *reg = wl_display_get_registry(dpy);
   wl_registry_add_listener(reg, &reg_listener, NULL);
   wl_display_roundtrip(dpy);
   struct wl_surface *ws = wl_compositor_create_surface(compositor);
   struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, ws);
   xdg_surface_add_listener(xs, &surf_listener, NULL);
   struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
   xdg_toplevel_add_listener(top, &top_listener, NULL);
   xdg_toplevel_set_title(top, "G15 Vulkan window test");
   wl_surface_commit(ws);
   while (!configured)
      wl_display_roundtrip(dpy);

   struct vk v;
   vk_open_ext(&v, VK_QUEUE_GRAPHICS_BIT,
               (const char *[]){VK_KHR_SURFACE_EXTENSION_NAME,
                                VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME},
               2, (const char *[]){VK_KHR_SWAPCHAIN_EXTENSION_NAME}, 1);
   VkWaylandSurfaceCreateInfoKHR wsi = {
      .sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR,
      .display = dpy,
      .surface = ws};
   VkSurfaceKHR surf;
   VK(vkCreateWaylandSurfaceKHR(v.inst, &wsi, NULL, &surf));
   VkBool32 ok = VK_FALSE;
   VK(vkGetPhysicalDeviceSurfaceSupportKHR(v.pdev, v.family, surf, &ok));
   if (!ok)
      return fprintf(stderr, "queue cannot present\n"), 1;

   VkSurfaceFormatKHR sf[64], use = {0};
   uint32_t n = 64;
   VK(vkGetPhysicalDeviceSurfaceFormatsKHR(v.pdev, surf, &n, sf));
   for (uint32_t i = 0; i < n; i++) {
      printf("surface format %d\n", sf[i].format);
      if (!use.format && (sf[i].format == VK_FORMAT_B8G8R8A8_UNORM ||
                          sf[i].format == VK_FORMAT_R8G8B8A8_UNORM))
         use = sf[i];
   }
   if (!use.format)
      return fprintf(stderr, "no 8-bit UNORM surface format\n"), 1;
   VkPresentModeKHR modes[8], mode = VK_PRESENT_MODE_FIFO_KHR;
   n = 8;
   VK(vkGetPhysicalDeviceSurfacePresentModesKHR(v.pdev, surf, &n, modes));
   for (uint32_t i = 0; i < n; i++)
      if (mailbox && modes[i] == VK_PRESENT_MODE_MAILBOX_KHR)
         mode = modes[i];

   VkAttachmentDescription att = {
      .format = use.format,
      .samples = 1,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
   VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription sub = {.colorAttachmentCount = 1,
                               .pColorAttachments = &ref};
   VkSubpassDependency dep = {
      .srcSubpass = VK_SUBPASS_EXTERNAL,
      .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
   VkRenderPassCreateInfo rpci = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &att,
      .subpassCount = 1,
      .pSubpasses = &sub,
      .dependencyCount = 1,
      .pDependencies = &dep};
   VkRenderPass rp;
   VK(vkCreateRenderPass(v.dev, &rpci, NULL, &rp));

   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v.dev, &plci, NULL, &pl));
   VkShaderModule vm = vk_shader(&v, vs, sizeof vs);
   VkShaderModule fm = vk_shader(&v, fs, sizeof fs);
   VkGraphicsPipelineCreateInfo gp = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages =
         (VkPipelineShaderStageCreateInfo[]){
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_VERTEX_BIT,
             .module = vm,
             .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
             .module = fm,
             .pName = "main"}},
      .pVertexInputState =
         &(VkPipelineVertexInputStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions =
               &(VkVertexInputBindingDescription){0, 20, 0},
            .vertexAttributeDescriptionCount = 2,
            .pVertexAttributeDescriptions =
               (VkVertexInputAttributeDescription[]){
                  {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
                  {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 8}}},
      .pInputAssemblyState =
         &(VkPipelineInputAssemblyStateCreateInfo){
            .sType =
               VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST},
      .pViewportState =
         &(VkPipelineViewportStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount = 1},
      .pRasterizationState =
         &(VkPipelineRasterizationStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .lineWidth = 1},
      .pMultisampleState =
         &(VkPipelineMultisampleStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = 1},
      .pColorBlendState =
         &(VkPipelineColorBlendStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1,
            .pAttachments =
               &(VkPipelineColorBlendAttachmentState){.colorWriteMask = 0xf}},
      .pDynamicState =
         &(VkPipelineDynamicStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = 2,
            .pDynamicStates =
               (VkDynamicState[]){VK_DYNAMIC_STATE_VIEWPORT,
                                  VK_DYNAMIC_STATE_SCISSOR}},
      .layout = pl,
      .renderPass = rp};
   VkPipeline pipe;
   VK(vkCreateGraphicsPipelines(v.dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe));

   struct buf vb =
      vk_buffer(&v, sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   memcpy(vb.map, verts, sizeof verts);

   VkSemaphoreCreateInfo si = {.sType =
                                  VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
   VkSemaphore avail;
   VK(vkCreateSemaphore(v.dev, &si, NULL, &avail));
   VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   VK(vkCreateFence(v.dev, &fci, NULL, &fence));

   struct chain c = {0};
   chain_make(&v, &c, surf, use, mode, rp);
   printf("%u images of format %d, %s\n", c.count, use.format,
          mode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO" : "MAILBOX");

   int f, chains = 1;
   double start = now();
   for (f = 0; f < frames && !closed; f++) {
      wl_display_dispatch_pending(dpy);
      if (resize && f && f % 60 == 0) {
         own_size = true;
         width = 200 + (f * 37) % 900;
         height = 150 + (f * 53) % 600;
      }

      uint32_t i;
      VkResult r = VK_ERROR_OUT_OF_DATE_KHR;
      if (c.w == width && c.h == height)
         r = vkAcquireNextImageKHR(v.dev, c.sc, 5000000000ull, avail,
                                   VK_NULL_HANDLE, &i);
      if (r == VK_ERROR_OUT_OF_DATE_KHR) {
         VK(vkDeviceWaitIdle(v.dev));
         chain_make(&v, &c, surf, use, mode, rp);
         chains++;
         r = vkAcquireNextImageKHR(v.dev, c.sc, 5000000000ull, avail,
                                   VK_NULL_HANDLE, &i);
      }
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
         fprintf(stderr, "frame %d: acquire = %s\n", f, vkresult(r));
         return 1;
      }

      VkCommandBuffer cmd = vk_begin(&v);
      int phase = f % 240 < 120 ? f % 240 : 240 - f % 240;
      VkClearValue clear = {{{0.1f, 0.2f + phase / 400.0f, 0.4f, 1.0f}}};
      VkRenderPassBeginInfo bi = {
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
         .renderPass = rp,
         .framebuffer = c.fbs[i],
         .renderArea = {{0, 0}, {c.w, c.h}},
         .clearValueCount = 1,
         .pClearValues = &clear};
      vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
      vkCmdBindVertexBuffers(cmd, 0, 1, &vb.buf, &(VkDeviceSize){0});
      float w = c.w / 2.0f;
      vkCmdSetViewport(cmd, 0, 1,
                       &(VkViewport){w * phase / 120.0f, 0, w, c.h, 0, 1});
      vkCmdSetScissor(cmd, 0, 1, &bi.renderArea);
      vkCmdDraw(cmd, 3, 1, 0, 0);
      vkCmdEndRenderPass(cmd);
      VK(vkEndCommandBuffer(cmd));

      VkPipelineStageFlags stage =
         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      VkSubmitInfo sub_info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                               .waitSemaphoreCount = 1,
                               .pWaitSemaphores = &avail,
                               .pWaitDstStageMask = &stage,
                               .commandBufferCount = 1,
                               .pCommandBuffers = &cmd,
                               .signalSemaphoreCount = 1,
                               .pSignalSemaphores = &c.done[i]};
      VK(vkQueueSubmit(v.queue, 1, &sub_info, fence));
      VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                             .waitSemaphoreCount = 1,
                             .pWaitSemaphores = &c.done[i],
                             .swapchainCount = 1,
                             .pSwapchains = &c.sc,
                             .pImageIndices = &i};
      r = vkQueuePresentKHR(v.queue, &pi);
      if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR &&
          r != VK_ERROR_OUT_OF_DATE_KHR) {
         fprintf(stderr, "frame %d: present = %s\n", f, vkresult(r));
         return 1;
      }
      VK(vkWaitForFences(v.dev, 1, &fence, VK_TRUE, 5000000000ull));
      VK(vkResetFences(v.dev, 1, &fence));
      vkFreeCommandBuffers(v.dev, v.pool, 1, &cmd);
   }
   double t = now() - start;
   printf("%d frames, %d swapchains, %.1f frames per second\n", f, chains,
          f / t);

   VK(vkDeviceWaitIdle(v.dev));
   chain_free(&v, &c);
   vkDestroyFence(v.dev, fence, NULL);
   vkDestroySemaphore(v.dev, avail, NULL);
   vk_buffer_free(&v, &vb);
   vkDestroyPipeline(v.dev, pipe, NULL);
   vkDestroyShaderModule(v.dev, vm, NULL);
   vkDestroyShaderModule(v.dev, fm, NULL);
   vkDestroyPipelineLayout(v.dev, pl, NULL);
   vkDestroyRenderPass(v.dev, rp, NULL);
   vkDestroySurfaceKHR(v.inst, surf, NULL);
   vk_close(&v);
   xdg_toplevel_destroy(top);
   xdg_surface_destroy(xs);
   wl_surface_destroy(ws);
   wl_display_disconnect(dpy);
   printf("PASS vkwin\n");
   return 0;
}
