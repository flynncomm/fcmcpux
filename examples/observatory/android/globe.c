/* The 2x and adaptive Observatory builds link this adapter. An independent
 * disk lets the CPU draw the halo during compute and retry entirely in C
 * without exposing the canvas to an incomplete or failed submission. */
#include "globe.h"
#include <android/log.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "globe_spv.h"

enum { DISK, ATLAS, BUFFERS };
#ifdef FCM_CANVAS_LOGICAL_HEIGHT
enum { MAX_RADIUS = 512 }; /* 192 logical pixels at 1440 / 540 */
#else
enum { MAX_RADIUS = 2*192 };
#endif
enum { SIDE = 2*MAX_RADIUS+1 };

typedef struct {
    uint32_t land[4096], oval[181*360], radio[90*90];
} Atlas;

_Static_assert(sizeof(GlobeParams)==52 && sizeof(Atlas)==309424, "globe.comp layouts");
_Static_assert(AURORA==0 && RADIO==1 && SURFACE==2, "globe.comp layers");

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped;
    bool coherent;
} Buffer;

struct GlobeGpu {
    pthread_t worker;
    atomic_bool ready;
    VkInstance instance;
    VkDevice device;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer commands;
    VkFence fence;
    VkDescriptorPool descriptors;
    VkDescriptorSetLayout bindings;
    VkDescriptorSet set;
    VkPipelineLayout layout;
    VkPipeline orbit, weather;
    Buffer buffers[BUFFERS];
    unsigned generation;
    bool have_land, have_grids, pending, disabled, active;
};

#define TRY(call) do { VkResult result_ = (call); if (result_ != VK_SUCCESS) return result_; } while (0)

/* API 26 also runs on Vulkan 1.0 devices. Only request core 1.1 features
 * after checking the physical device; use no post-1.0 loader symbols. */
static VkResult open_device(GlobeGpu *g, VkPhysicalDevice physical)
{
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physical,&props);
    if (props.apiVersion < VK_API_VERSION_1_1) return VK_ERROR_FEATURE_NOT_PRESENT;
    PFN_vkGetPhysicalDeviceFeatures2 features = (PFN_vkGetPhysicalDeviceFeatures2)
        vkGetInstanceProcAddr(g->instance,"vkGetPhysicalDeviceFeatures2");
    if (!features) return VK_ERROR_FEATURE_NOT_PRESENT;
    VkPhysicalDevice16BitStorageFeatures storage = {
        .sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES
    };
    VkPhysicalDeviceFeatures2 supported = {
        .sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext=&storage
    };
    features(physical,&supported);
    if (!storage.storageBuffer16BitAccess) return VK_ERROR_FEATURE_NOT_PRESENT;

    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,NULL);
    VkQueueFamilyProperties *families = calloc(n,sizeof *families);
    if (!families) return VK_ERROR_OUT_OF_HOST_MEMORY;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families);
    uint32_t family = 0;
    while (family<n && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) ++family;
    free(families);
    if (family==n) return VK_ERROR_FEATURE_NOT_PRESENT;

    float priority = 1;
    VkDeviceQueueCreateInfo q = {
        .sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex=family,
        .queueCount=1, .pQueuePriorities=&priority
    };
    VkPhysicalDevice16BitStorageFeatures enable = {
        .sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES,
        .storageBuffer16BitAccess=VK_TRUE
    };
    VkDeviceCreateInfo device = {
        .sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext=&enable,
        .queueCreateInfoCount=1, .pQueueCreateInfos=&q
    };
    TRY(vkCreateDevice(physical,&device,NULL,&g->device));
    vkGetDeviceQueue(g->device,family,0,&g->queue);
    VkCommandPoolCreateInfo pool = {
        .sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex=family,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT
    };
    TRY(vkCreateCommandPool(g->device,&pool,NULL,&g->pool));
    VkCommandBufferAllocateInfo alloc = {
        .sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool=g->pool,
        .level=VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount=1
    };
    TRY(vkAllocateCommandBuffers(g->device,&alloc,&g->commands));
    VkFenceCreateInfo fence = {.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    return vkCreateFence(g->device,&fence,NULL,&g->fence);
}

static VkResult bind_buffer(GlobeGpu *g, const VkPhysicalDeviceMemoryProperties *memory,
                            uint32_t binding, VkDeviceSize size)
{
    Buffer *b = &g->buffers[binding];
    VkBufferCreateInfo info = {
        .sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size=size,
        .usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .sharingMode=VK_SHARING_MODE_EXCLUSIVE
    };
    TRY(vkCreateBuffer(g->device,&info,NULL,&b->buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g->device,b->buffer,&req);
    /* CPU readback from uncached device memory can dominate the whole frame. */
    VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    uint32_t type = 0;
    while (type<memory->memoryTypeCount && (!(req.memoryTypeBits & (1u<<type)) ||
           (memory->memoryTypes[type].propertyFlags & flags)!=flags)) ++type;
    if (type==memory->memoryTypeCount) return VK_ERROR_FEATURE_NOT_PRESENT;
    b->coherent = (memory->memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
    VkMemoryAllocateInfo alloc = {
        .sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize=req.size, .memoryTypeIndex=type
    };
    TRY(vkAllocateMemory(g->device,&alloc,NULL,&b->memory));
    TRY(vkBindBufferMemory(g->device,b->buffer,b->memory,0));
    TRY(vkMapMemory(g->device,b->memory,0,VK_WHOLE_SIZE,0,&b->mapped));
    VkDescriptorBufferInfo buffer = {b->buffer,0,size};
    VkWriteDescriptorSet write = {
        .sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet=g->set, .dstBinding=binding,
        .descriptorCount=1, .descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo=&buffer
    };
    vkUpdateDescriptorSets(g->device,1,&write,0,NULL);
    return VK_SUCCESS;
}

static VkResult pipeline(GlobeGpu *g, VkPipeline *out, const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo module = {
        .sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize=bytes, .pCode=code
    };
    VkShaderModule shader;
    TRY(vkCreateShaderModule(g->device,&module,NULL,&shader));
    VkComputePipelineCreateInfo compute = {
        .sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout=g->layout,
        .stage={.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage=VK_SHADER_STAGE_COMPUTE_BIT, .module=shader, .pName="main"}
    };
    VkResult result = vkCreateComputePipelines(g->device,VK_NULL_HANDLE,1,&compute,NULL,out);
    vkDestroyShaderModule(g->device,shader,NULL);
    return result;
}

static VkResult setup(GlobeGpu *g)
{
    VkApplicationInfo app = {
        .sType=VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName="Observatory",
        .apiVersion=VK_API_VERSION_1_1
    };
    VkInstanceCreateInfo instance = {
        .sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo=&app
    };
    TRY(vkCreateInstance(&instance,NULL,&g->instance));
    VkPhysicalDevice physical;
    uint32_t n = 1;
    VkResult result = vkEnumeratePhysicalDevices(g->instance,&n,&physical);
    if (result!=VK_SUCCESS && result!=VK_INCOMPLETE) return result;
    if (!n) return VK_ERROR_FEATURE_NOT_PRESENT;
    TRY(open_device(g,physical));

    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,BUFFERS};
    VkDescriptorPoolCreateInfo pool = {
        .sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets=1,
        .poolSizeCount=1, .pPoolSizes=&size
    };
    TRY(vkCreateDescriptorPool(g->device,&pool,NULL,&g->descriptors));
    VkDescriptorSetLayoutBinding bindings[BUFFERS];
    for (uint32_t i=0; i<BUFFERS; ++i)
        bindings[i] = (VkDescriptorSetLayoutBinding){i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,
                                                     VK_SHADER_STAGE_COMPUTE_BIT,NULL};
    VkDescriptorSetLayoutCreateInfo set = {
        .sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount=BUFFERS, .pBindings=bindings
    };
    TRY(vkCreateDescriptorSetLayout(g->device,&set,NULL,&g->bindings));
    VkDescriptorSetAllocateInfo alloc = {
        .sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool=g->descriptors,
        .descriptorSetCount=1, .pSetLayouts=&g->bindings
    };
    TRY(vkAllocateDescriptorSets(g->device,&alloc,&g->set));
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(GlobeParams)};
    VkPipelineLayoutCreateInfo layout = {
        .sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount=1,
        .pSetLayouts=&g->bindings, .pushConstantRangeCount=1, .pPushConstantRanges=&push
    };
    TRY(vkCreatePipelineLayout(g->device,&layout,NULL,&g->layout));
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    TRY(bind_buffer(g,&memory,DISK,SIDE*SIDE*sizeof(uint16_t)));
    TRY(bind_buffer(g,&memory,ATLAS,sizeof(Atlas)));
    TRY(pipeline(g,&g->orbit,orbit_spv,sizeof orbit_spv));
    return pipeline(g,&g->weather,weather_spv,sizeof weather_spv);
}

static void release(GlobeGpu *g)
{
    VkDevice d = g->device;
    if (d) {
        if (g->pending) vkDeviceWaitIdle(d);
        vkDestroyCommandPool(d,g->pool,NULL);
        vkDestroyFence(d,g->fence,NULL);
        vkDestroyPipeline(d,g->orbit,NULL);
        vkDestroyPipeline(d,g->weather,NULL);
        vkDestroyPipelineLayout(d,g->layout,NULL);
        vkDestroyDescriptorPool(d,g->descriptors,NULL);
        vkDestroyDescriptorSetLayout(d,g->bindings,NULL);
        for (int i=0; i<BUFFERS; ++i) {
            Buffer *b = &g->buffers[i];
            if (b->mapped) vkUnmapMemory(d,b->memory);
            vkDestroyBuffer(d,b->buffer,NULL);
            vkFreeMemory(d,b->memory,NULL);
        }
        vkDestroyDevice(d,NULL);
    }
    if (g->instance) vkDestroyInstance(g->instance,NULL);
}

static void disable(GlobeGpu *g, VkResult error)
{
    __android_log_print(ANDROID_LOG_WARN,"Observatory","Using CPU globe (Vulkan result %d)",error);
    g->disabled = true;
}

/* Pipeline creation can take several frames. The worker owns the entire
 * context until it publishes ready. It never touches the view or its data. */
static void *initialize(void *arg)
{
    GlobeGpu *g = arg;
    VkResult result = setup(g);
    if (result!=VK_SUCCESS) {
        disable(g,result);
        release(g);
    } else {
        atomic_store_explicit(&g->ready,true,memory_order_release);
    }
    return NULL;
}

GlobeGpu *globe_create(void)
{
    GlobeGpu *g = calloc(1,sizeof *g);
    if (!g) return NULL;
    atomic_init(&g->ready,false);
    if (pthread_create(&g->worker,NULL,initialize,g)!=0) {
        free(g);
        return NULL;
    }
    return g;
}

void globe_destroy(GlobeGpu *g)
{
    if (!g) return;
    pthread_join(g->worker,NULL);
    if (atomic_load(&g->ready)) release(g);
    free(g);
}

static VkMappedMemoryRange range(const Buffer *b)
{
    return (VkMappedMemoryRange){
        .sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory=b->memory, .size=VK_WHOLE_SIZE
    };
}

static VkResult dispatch(GlobeGpu *g, const GlobeParams *p, const Weather *w,
                         const unsigned char *land)
{
    Buffer *input = &g->buffers[ATLAS];
    Atlas *atlas = input->mapped;
    bool changed = !g->have_land;
    if (!g->have_land) {
        memcpy(atlas->land,land,sizeof atlas->land);
        g->have_land = true;
    }
    /* A correction can have the same timestamp as the previous grid. */
    if ((p->layer==AURORA || p->layer==RADIO) && (!g->have_grids || w->generation!=g->generation)) {
        for (size_t i=0; i<sizeof w->oval; ++i) atlas->oval[i] = w->oval[i];
        for (size_t i=0; i<sizeof w->radio/sizeof *w->radio; ++i) atlas->radio[i] = w->radio[i];
        g->generation = w->generation;
        g->have_grids = changed = true;
    }
    if (changed && !input->coherent) {
        VkMappedMemoryRange m = range(input);
        TRY(vkFlushMappedMemoryRanges(g->device,1,&m));
    }
    VkCommandBuffer cmd = g->commands;
    TRY(vkResetFences(g->device,1,&g->fence));
    TRY(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin = {
        .sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
    };
    TRY(vkBeginCommandBuffer(cmd,&begin));
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,p->layer<0 ? g->orbit : g->weather);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,g->layout,0,1,&g->set,0,NULL);
    vkCmdPushConstants(cmd,g->layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof *p,p);
    uint32_t side = 2*p->radius+1;
    vkCmdDispatch(cmd,(side+15)/16,(side+7)/8,1);
    VkMemoryBarrier barrier = {
        .sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask=VK_ACCESS_HOST_READ_BIT
    };
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                         0,1,&barrier,0,NULL,0,NULL);
    TRY(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit = {
        .sType=VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount=1, .pCommandBuffers=&cmd
    };
    return vkQueueSubmit(g->queue,1,&submit,g->fence);
}

bool globe_submit(GlobeGpu *g, const GlobeParams *p, const Weather *w,
                  const unsigned char land[static 16384])
{
    if (!g || !atomic_load_explicit(&g->ready,memory_order_acquire)) return false;
    if (g->disabled || g->pending || p->radius<=0 || p->radius>MAX_RADIUS) return false;
    VkResult result = dispatch(g,p,w,land);
    if (result!=VK_SUCCESS) {
        disable(g,result);
        return false;
    }
    g->pending = true;
    return true;
}

const uint16_t *globe_finish(GlobeGpu *g)
{
    if (!g || !atomic_load(&g->ready) || !g->pending || g->disabled) return NULL;
    /* On a timeout, leave the in-flight allocation alone until teardown.
     * The CPU can immediately render into its own framebuffer. */
    VkResult result = vkWaitForFences(g->device,1,&g->fence,VK_TRUE,100000000);
    Buffer *output = &g->buffers[DISK];
    if (result==VK_SUCCESS) {
        g->pending = false;
        if (!output->coherent) {
            VkMappedMemoryRange m = range(output);
            result = vkInvalidateMappedMemoryRanges(g->device,1,&m);
        }
    }
    if (result!=VK_SUCCESS) {
        disable(g,result);
        return NULL;
    }
    if (!g->active) {
        __android_log_write(ANDROID_LOG_INFO,"Observatory","Vulkan globe active");
        g->active = true;
    }
    return output->mapped;
}
