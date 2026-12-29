/* Create an instance and a device, print the name and some limits. */
#include "vkutil.h"

int
main(void)
{
   struct vk v;
   vk_open(&v, VK_QUEUE_COMPUTE_BIT);
   const VkPhysicalDeviceLimits *l = &v.props.limits;
   uint32_t ver = v.props.apiVersion;
   printf("device            %s\n", v.props.deviceName);
   printf("api version       %u.%u.%u\n", VK_API_VERSION_MAJOR(ver),
          VK_API_VERSION_MINOR(ver), VK_API_VERSION_PATCH(ver));
   printf("queue families    using %u\n", v.family);
   printf("max image 2D      %u\n", l->maxImageDimension2D);
   printf("max push constant %u\n", l->maxPushConstantsSize);
   printf("max storage range %u\n", l->maxStorageBufferRange);
   printf("workgroup         %u x %u x %u, %u invocations\n",
          l->maxComputeWorkGroupSize[0], l->maxComputeWorkGroupSize[1],
          l->maxComputeWorkGroupSize[2], l->maxComputeWorkGroupInvocations);
   printf("shared memory     %u\n", l->maxComputeSharedMemorySize);
   for (uint32_t i = 0; i < v.mem.memoryHeapCount; i++)
      printf("heap %u            %llu MiB\n", i,
             (unsigned long long)(v.mem.memoryHeaps[i].size >> 20));

   VkPhysicalDeviceFeatures f;
   vkGetPhysicalDeviceFeatures(v.pdev, &f);
   uint32_t on = 0;
   for (size_t i = 0; i < sizeof f / sizeof(VkBool32); i++)
      on += ((const VkBool32 *)&f)[i] != 0;
   printf("core features     %u of %zu\n", on, sizeof f / sizeof(VkBool32));
   vk_close(&v);
   puts("PASS vkinfo");
   return 0;
}
