/* Creates a compute pipeline from each SPIR-V file and submits one dispatch of
 * one workgroup with it. Descriptors all point into one buffer. Meant for the
 * fake G15 (drm-shim), where nothing runs; -n leaves out the submission.
 *
 *   vkcompile [-n] FILE.spv...
 *
 * Prints PASS, FAIL or SKIP (needs images or samplers) per file. */
#include "vkutil.h"
#include <stdbool.h>

#define MAX_IDS   65536
#define MAX_BIND  64
#define MAX_COUNT 16

struct id {
   uint16_t op;
   uint32_t a, b;      /* pointer: class, type; array: element, length id */
   uint32_t value;     /* constant */
   int32_t set, binding;
   bool buffer_block;
};

struct res {
   uint32_t set;
   VkDescriptorSetLayoutBinding b;
};

/* Returns the number of resources, -1 for an unsupported kind. */
static int
reflect(const uint32_t *w, size_t n, struct res *res, uint32_t *push,
        char *entry, size_t entry_size)
{
   static struct id ids[MAX_IDS];
   memset(ids, 0, sizeof ids);
   for (int i = 0; i < MAX_IDS; i++)
      ids[i].set = ids[i].binding = -1;
   int count = 0;
   *push = 0;
   if (n < 5 || w[0] != 0x07230203 || w[3] >= MAX_IDS)
      return -2;

   for (size_t i = 5; i < n;) {
      uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
      const uint32_t *p = w + i;
      if (!len || i + len > n)
         return -2;
      i += len;
      switch (op) {
      case 15: /* EntryPoint */
         snprintf(entry, entry_size, "%s", (const char *)(p + 3));
         break;
      case 71: /* Decorate */
         if (p[2] == 34)
            ids[p[1]].set = p[3];
         else if (p[2] == 33)
            ids[p[1]].binding = p[3];
         else if (p[2] == 3)
            ids[p[1]].buffer_block = true;
         break;
      case 32: /* TypePointer */
         ids[p[1]] = (struct id){.op = op, .a = p[2], .b = p[3]};
         break;
      case 28: /* TypeArray */
      case 29: /* TypeRuntimeArray */
         ids[p[1]].op = op;
         ids[p[1]].a = p[2];
         ids[p[1]].b = op == 28 ? p[3] : 0;
         break;
      case 25: case 26: case 27: case 30:
         ids[p[1]].op = op;
         break;
      case 43: /* Constant */
      case 50:
         ids[p[2]].value = p[3];
         break;
      case 59: { /* Variable */
         uint32_t cls = p[3];
         if (cls == 9) {
            *push = 256;
            break;
         }
         if (cls != 0 && cls != 2 && cls != 12)
            break;
         struct id *t = &ids[ids[p[1]].b];
         uint32_t num = 1;
         if (t->op == 28 || t->op == 29) {
            num = t->op == 28 ? ids[t->b].value : 1;
            t = &ids[t->a];
         }
         if (cls == 0)
            return -1;
         if (count == MAX_BIND || num > MAX_COUNT)
            return -2;
         struct id *v = &ids[p[2]];
         struct res r = {
            .set = v->set < 0 ? 0 : v->set,
            .b = {.binding = v->binding < 0 ? 0 : v->binding,
                  .descriptorType = cls == 12 || t->buffer_block
                                       ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                       : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                  .descriptorCount = num,
                  .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
         /* Several views of one buffer share the binding. */
         bool seen = false;
         for (int k = 0; k < count; k++)
            seen |= res[k].set == r.set && res[k].b.binding == r.b.binding;
         if (!seen)
            res[count++] = r;
         break;
      }
      }
   }
   return count;
}

static const char *
run(struct vk *v, struct buf *data, const uint32_t *code, size_t size,
    bool submit, char *why, size_t why_size)
{
   struct res res[MAX_BIND];
   uint32_t push;
   char entry[128] = "main";
   int n = reflect(code, size / 4, res, &push, entry, sizeof entry);
   if (n < 0) {
      snprintf(why, why_size, n == -1 ? "images or samplers" : "reflection");
      return n == -1 ? "SKIP" : "FAIL";
   }

   uint32_t sets = 0;
   for (int i = 0; i < n; i++)
      if (res[i].set + 1 > sets)
         sets = res[i].set + 1;
   if (sets > 8) {
      snprintf(why, why_size, "too many sets");
      return "FAIL";
   }

   VkDescriptorSetLayout sl[8];
   for (uint32_t s = 0; s < sets; s++) {
      VkDescriptorSetLayoutBinding b[MAX_BIND];
      uint32_t c = 0;
      for (int i = 0; i < n; i++)
         if (res[i].set == s)
            b[c++] = res[i].b;
      VkDescriptorSetLayoutCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
         .bindingCount = c,
         .pBindings = b};
      VK(vkCreateDescriptorSetLayout(v->dev, &ci, NULL, &sl[s]));
   }
   VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = sets,
      .pSetLayouts = sl,
      .pushConstantRangeCount = push ? 1 : 0,
      .pPushConstantRanges = &range};
   VkPipelineLayout pl;
   VK(vkCreatePipelineLayout(v->dev, &plci, NULL, &pl));

   VkShaderModule mod = vk_shader(v, code, size);
   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = mod,
                .pName = entry},
      .layout = pl};
   VkPipeline pipe = VK_NULL_HANDLE;
   VkResult r =
      vkCreateComputePipelines(v->dev, VK_NULL_HANDLE, 1, &cpci, NULL, &pipe);
   const char *verdict = "PASS";
   if (r != VK_SUCCESS) {
      snprintf(why, why_size, "pipeline %s", vkresult(r));
      verdict = "FAIL";
   } else if (submit) {
      VkDescriptorPoolSize sizes[2] = {
         {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, MAX_BIND * MAX_COUNT},
         {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_BIND * MAX_COUNT}};
      VkDescriptorPoolCreateInfo dpci = {
         .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
         .maxSets = 8,
         .poolSizeCount = 2,
         .pPoolSizes = sizes};
      VkDescriptorPool dp;
      VK(vkCreateDescriptorPool(v->dev, &dpci, NULL, &dp));
      VkDescriptorSet set[8];
      if (sets) {
         VkDescriptorSetAllocateInfo ai = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = dp,
            .descriptorSetCount = sets,
            .pSetLayouts = sl};
         VK(vkAllocateDescriptorSets(v->dev, &ai, set));
      }
      for (int i = 0; i < n; i++) {
         for (uint32_t e = 0; e < res[i].b.descriptorCount; e++) {
            VkDescriptorBufferInfo bi = {data->buf, 0, 65536};
            VkWriteDescriptorSet w = {
               .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
               .dstSet = set[res[i].set],
               .dstBinding = res[i].b.binding,
               .dstArrayElement = e,
               .descriptorCount = 1,
               .descriptorType = res[i].b.descriptorType,
               .pBufferInfo = &bi};
            vkUpdateDescriptorSets(v->dev, 1, &w, 0, NULL);
         }
      }
      VkCommandBuffer cmd = vk_begin(v);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
      if (sets)
         vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0,
                                 sets, set, 0, NULL);
      if (push) {
         uint8_t zero[256] = {0};
         vkCmdPushConstants(cmd, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, push,
                            zero);
      }
      vkCmdDispatch(cmd, 1, 1, 1);
      vk_run(v, cmd);
      vkDestroyDescriptorPool(v->dev, dp, NULL);
   }

   vkDestroyPipeline(v->dev, pipe, NULL);
   vkDestroyShaderModule(v->dev, mod, NULL);
   vkDestroyPipelineLayout(v->dev, pl, NULL);
   for (uint32_t s = 0; s < sets; s++)
      vkDestroyDescriptorSetLayout(v->dev, sl[s], NULL);
   return verdict;
}

int
main(int argc, char **argv)
{
   bool submit = true;
   int first = 1, fails = 0;
   if (argc > 1 && !strcmp(argv[1], "-n")) {
      submit = false;
      first = 2;
   }
   /* Unknown shaders with made-up inputs may loop forever or fault. */
   const char *preload = getenv("LD_PRELOAD");
   if (submit && !(preload && strstr(preload, "drm_shim"))) {
      fprintf(stderr, "not on the drm-shim: compiling only\n");
      submit = false;
   }
   struct vk v;
   vk_open(&v, VK_QUEUE_COMPUTE_BIT);
   struct buf data = vk_buffer(&v, 65536,
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   for (int i = first; i < argc; i++) {
      static uint32_t code[4 << 20];
      FILE *f = fopen(argv[i], "rb");
      size_t size = f ? fread(code, 1, sizeof code, f) : 0;
      if (f)
         fclose(f);
      char why[256] = "";
      const char *verdict =
         run(&v, &data, code, size, submit, why, sizeof why);
      printf("%s %s%s%s\n", verdict, argv[i], *why ? ": " : "", why);
      fflush(stdout);
      fails += !strcmp(verdict, "FAIL");
   }
   vk_buffer_free(&v, &data);
   vk_close(&v);
   return fails != 0;
}
