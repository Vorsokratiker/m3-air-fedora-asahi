/* Shared helpers of the Vulkan test programs. Everything exits on error:
 * exit code 1 = failed, 2 = no usable Vulkan device. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define VK(call)                                                               \
   do {                                                                        \
      VkResult r_ = (call);                                                    \
      if (r_ != VK_SUCCESS) {                                                  \
         fprintf(stderr, "%s:%d: %s = %s\n", __FILE__, __LINE__, #call,        \
                 vkresult(r_));                                                \
         exit(1);                                                              \
      }                                                                        \
   } while (0)

static inline const char *
vkresult(VkResult r)
{
   static char buf[32];
   switch (r) {
#define C(x) case x: return #x
   C(VK_SUCCESS);
   C(VK_NOT_READY);
   C(VK_TIMEOUT);
   C(VK_INCOMPLETE);
   C(VK_ERROR_OUT_OF_HOST_MEMORY);
   C(VK_ERROR_OUT_OF_DEVICE_MEMORY);
   C(VK_ERROR_INITIALIZATION_FAILED);
   C(VK_ERROR_DEVICE_LOST);
   C(VK_ERROR_MEMORY_MAP_FAILED);
   C(VK_ERROR_LAYER_NOT_PRESENT);
   C(VK_ERROR_EXTENSION_NOT_PRESENT);
   C(VK_ERROR_FEATURE_NOT_PRESENT);
   C(VK_ERROR_INCOMPATIBLE_DRIVER);
   C(VK_ERROR_FORMAT_NOT_SUPPORTED);
   C(VK_ERROR_UNKNOWN);
#undef C
   default: snprintf(buf, sizeof buf, "VkResult %d", r); return buf;
   }
}

struct vk {
   VkInstance inst;
   VkPhysicalDevice pdev;
   VkPhysicalDeviceProperties props;
   VkPhysicalDeviceMemoryProperties mem;
   uint32_t family;
   VkDevice dev;
   VkQueue queue;
   VkCommandPool pool;
};

/* All waits are bounded, so that a dead GPU ends the program. */
#define VK_WAIT_NS (10ull * 1000 * 1000 * 1000)

/* Feature structs for vk_open_ext. */
static const void *vk_device_next __attribute__((unused));
static VkBool32 vk_robust __attribute__((unused)); /* robustBufferAccess */
static uint32_t vk_api __attribute__((unused)) = VK_API_VERSION_1_0;

static inline void
vk_open_ext(struct vk *v, VkQueueFlags need, const char *const *inst_ext,
            unsigned inst_count, const char *const *dev_ext, unsigned dev_count)
{
   memset(v, 0, sizeof *v);
   VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                            .pApplicationName = "g15-vulkan-test",
                            .apiVersion = vk_api};
   VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                               .pApplicationInfo = &app,
                               .enabledExtensionCount = inst_count,
                               .ppEnabledExtensionNames = inst_ext};
   VkResult r = vkCreateInstance(&ici, NULL, &v->inst);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "vkCreateInstance = %s\n", vkresult(r));
      exit(2);
   }

   uint32_t n = 1;
   r = vkEnumeratePhysicalDevices(v->inst, &n, &v->pdev);
   if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0) {
      fprintf(stderr, "vkEnumeratePhysicalDevices = %s, %u devices\n",
              vkresult(r), n);
      exit(2);
   }
   vkGetPhysicalDeviceProperties(v->pdev, &v->props);
   vkGetPhysicalDeviceMemoryProperties(v->pdev, &v->mem);

   VkQueueFamilyProperties fam[8];
   n = 8;
   vkGetPhysicalDeviceQueueFamilyProperties(v->pdev, &n, fam);
   for (v->family = 0; v->family < n; v->family++)
      if ((fam[v->family].queueFlags & need) == need)
         break;
   if (v->family == n) {
      fprintf(stderr, "no queue family with flags 0x%x\n", need);
      exit(2);
   }

   float prio = 1;
   VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = v->family,
      .queueCount = 1,
      .pQueuePriorities = &prio};
   VkPhysicalDeviceFeatures have, on = {0};
   vkGetPhysicalDeviceFeatures(v->pdev, &have);
   on.logicOp = have.logicOp;
   on.robustBufferAccess = vk_robust;
   /* Some tests store from there. */
   on.vertexPipelineStoresAndAtomics = have.vertexPipelineStoresAndAtomics;
   VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                             .pNext = vk_device_next,
                             .queueCreateInfoCount = 1,
                             .pQueueCreateInfos = &qci,
                             .enabledExtensionCount = dev_count,
                             .ppEnabledExtensionNames = dev_ext,
                             .pEnabledFeatures = &on};
   VK(vkCreateDevice(v->pdev, &dci, NULL, &v->dev));
   vkGetDeviceQueue(v->dev, v->family, 0, &v->queue);

   VkCommandPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = v->family};
   VK(vkCreateCommandPool(v->dev, &pci, NULL, &v->pool));
}

static inline void
vk_open(struct vk *v, VkQueueFlags need)
{
   vk_open_ext(v, need, NULL, 0, NULL, 0);
}

static inline void
vk_close(struct vk *v)
{
   vkDestroyCommandPool(v->dev, v->pool, NULL);
   vkDestroyDevice(v->dev, NULL);
   vkDestroyInstance(v->inst, NULL);
}

static inline VkDeviceMemory
vk_alloc(struct vk *v, VkMemoryRequirements req, VkMemoryPropertyFlags flags)
{
   for (uint32_t i = 0; i < v->mem.memoryTypeCount; i++) {
      if (!(req.memoryTypeBits & (1u << i)) ||
          (v->mem.memoryTypes[i].propertyFlags & flags) != flags)
         continue;
      VkMemoryAllocateInfo ai = {.sType =
                                    VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                 .allocationSize = req.size,
                                 .memoryTypeIndex = i};
      VkDeviceMemory m;
      VK(vkAllocateMemory(v->dev, &ai, NULL, &m));
      return m;
   }
   fprintf(stderr, "no memory type with flags 0x%x\n", flags);
   exit(1);
}

#define VK_HOST                                                                \
   (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)

struct buf {
   VkBuffer buf;
   VkDeviceMemory mem;
   void *map;
};

static inline struct buf
vk_buffer(struct vk *v, VkDeviceSize size, VkBufferUsageFlags usage)
{
   struct buf b;
   VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = size,
                             .usage = usage};
   VK(vkCreateBuffer(v->dev, &bci, NULL, &b.buf));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(v->dev, b.buf, &req);
   b.mem = vk_alloc(v, req, VK_HOST);
   VK(vkBindBufferMemory(v->dev, b.buf, b.mem, 0));
   VK(vkMapMemory(v->dev, b.mem, 0, VK_WHOLE_SIZE, 0, &b.map));
   return b;
}

static inline void
vk_buffer_free(struct vk *v, struct buf *b)
{
   vkDestroyBuffer(v->dev, b->buf, NULL);
   vkFreeMemory(v->dev, b->mem, NULL);
}

static inline VkShaderModule
vk_shader(struct vk *v, const uint32_t *code, size_t size)
{
   VkShaderModuleCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = size,
      .pCode = code};
   VkShaderModule m;
   VK(vkCreateShaderModule(v->dev, &ci, NULL, &m));
   return m;
}

static inline VkCommandBuffer
vk_begin(struct vk *v)
{
   VkCommandBufferAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = v->pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
   VkCommandBuffer cmd;
   VK(vkAllocateCommandBuffers(v->dev, &ai, &cmd));
   VkCommandBufferBeginInfo bi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   VK(vkBeginCommandBuffer(cmd, &bi));
   return cmd;
}

static inline void
vk_run(struct vk *v, VkCommandBuffer cmd)
{
   VK(vkEndCommandBuffer(cmd));
   VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   VK(vkCreateFence(v->dev, &fci, NULL, &fence));
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                      .commandBufferCount = 1,
                      .pCommandBuffers = &cmd};
   VK(vkQueueSubmit(v->queue, 1, &si, fence));
   VK(vkWaitForFences(v->dev, 1, &fence, VK_TRUE, VK_WAIT_NS));
   vkDestroyFence(v->dev, fence, NULL);
   vkFreeCommandBuffers(v->dev, v->pool, 1, &cmd);
}
