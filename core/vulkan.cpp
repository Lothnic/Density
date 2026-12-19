#include "film.h"
#include <vulkan/vulkan.h>
#include "shader.h"
#include "crystal_shader.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <memory>
#include <stdexcept>
namespace {
using namespace std;
void check(VkResult r){
    if(r!=VK_SUCCESS)throw runtime_error("Vulkan status "+to_string(r));
}
struct Buffer {
    VkBuffer b{}; VkDeviceMemory mem{};
    void release(VkDevice d){
        vkDestroyBuffer(d,b,nullptr);vkFreeMemory(d,mem,nullptr);*this={};
    }
};
struct GPU {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice d{};
    VkQueue queue{};
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkShaderModule module{};
    VkPipeline pipeline{};
    VkShaderModule crystalModule{};
    VkPipeline crystalPasses[2]{};  // crystal.comp cell and scan passes; null without 64-bit support
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkCommandPool commands{};
    VkCommandBuffer cb{};
    Buffer stage,data;
    void* mapped{};
    VkDeviceSize capacity{};
    uint limit{};
    string name;
    bool software=true;
    ~GPU(){
        if(d){
            vkDeviceWaitIdle(d);
            if(mapped)vkUnmapMemory(d,stage.mem);
            stage.release(d);data.release(d);
            vkDestroyCommandPool(d,commands,nullptr);
            vkDestroyDescriptorPool(d,pool,nullptr);
            vkDestroyPipeline(d,pipeline,nullptr);
            for(auto p:crystalPasses)vkDestroyPipeline(d,p,nullptr);
            vkDestroyShaderModule(d,crystalModule,nullptr);
            vkDestroyShaderModule(d,module,nullptr);
            vkDestroyPipelineLayout(d,layout,nullptr);
            vkDestroyDescriptorSetLayout(d,setLayout,nullptr);
            vkDestroyDevice(d,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    void init(){
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion=VK_API_VERSION_1_2;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo=&app;
        check(vkCreateInstance(&ci,nullptr,&instance));
        uint n=0;
        check(vkEnumeratePhysicalDevices(instance,&n,nullptr));
        if(!n)throw runtime_error("No Vulkan devices");
        vector<VkPhysicalDevice> devices(n);
        check(vkEnumeratePhysicalDevices(instance,&n,devices.data()));
        int best=-1;uint family=0;
        for(auto pd:devices){
            VkPhysicalDeviceProperties pr;
            vkGetPhysicalDeviceProperties(pd,&pr);
            uint q=0;vkGetPhysicalDeviceQueueFamilyProperties(pd,&q,nullptr);
            vector<VkQueueFamilyProperties> queues(q);
            vkGetPhysicalDeviceQueueFamilyProperties(pd,&q,queues.data());
            for(uint j=0;j<q;++j)if(queues[j].queueFlags&VK_QUEUE_COMPUTE_BIT){
                bool cpu=pr.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU;
                int score=cpu?0:(pr.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?20:10);
                if(score>best){
                    physical=pd;family=j;best=score;name=pr.deviceName;
                    limit=pr.limits.maxStorageBufferRange;software=cpu;
                }
            }
        }
        if(!physical)throw runtime_error("No Vulkan compute queue");
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        // The crystal engine needs 64-bit integers and floats and int64 buffer atomics (Vulkan 1.2).
        VkPhysicalDeviceProperties pr;vkGetPhysicalDeviceProperties(physical,&pr);
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        bool crystal=false;
        if(pr.apiVersion>=VK_API_VERSION_1_2){
            f2.pNext=&f12;
            vkGetPhysicalDeviceFeatures2(physical,&f2);
            crystal=f2.features.shaderInt64 && f2.features.shaderFloat64 && f12.shaderBufferInt64Atomics;
        }
        VkPhysicalDeviceVulkan12Features want12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 want{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        want.pNext=&want12;
        want.features.shaderInt64=want.features.shaderFloat64=want12.shaderBufferInt64Atomics=VK_TRUE;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
        if(crystal)di.pNext=&want;
        check(vkCreateDevice(physical,&di,nullptr,&d));vkGetDeviceQueue(d,family,0,&queue);
        VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        si.bindingCount=1;si.pBindings=&binding;
        check(vkCreateDescriptorSetLayout(d,&si,nullptr,&setLayout));
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Params)};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&setLayout;li.pushConstantRangeCount=1;li.pPushConstantRanges=&range;
        check(vkCreatePipelineLayout(d,&li,nullptr,&layout));
        VkShaderModuleCreateInfo sh{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sh.codeSize=sizeof(filmCode);sh.pCode=filmCode;
        check(vkCreateShaderModule(d,&sh,nullptr,&module));
        VkComputePipelineCreateInfo pi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pi.layout=layout;
        pi.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pi.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pi.stage.module=module;pi.stage.pName="main";
        check(vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&pi,nullptr,&pipeline));
        if(crystal){
            sh.codeSize=sizeof(crystalCode);sh.pCode=crystalCode;
            check(vkCreateShaderModule(d,&sh,nullptr,&crystalModule));
            pi.stage.module=crystalModule;
            for(int pass=0;pass<2;++pass){
                VkSpecializationMapEntry entry{0,0,sizeof(int)};
                VkSpecializationInfo spec{1,&entry,sizeof(int),&pass};
                pi.stage.pSpecializationInfo=&spec;
                check(vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&pi,nullptr,&crystalPasses[pass]));
            }
        }
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets=1;info.poolSizeCount=1;info.pPoolSizes=&size;
        check(vkCreateDescriptorPool(d,&info,nullptr,&pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=pool;ai.descriptorSetCount=1;ai.pSetLayouts=&setLayout;
        check(vkAllocateDescriptorSets(d,&ai,&set));
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.queueFamilyIndex=family;cp.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        check(vkCreateCommandPool(d,&cp,nullptr,&commands));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool=commands;ca.commandBufferCount=1;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        check(vkAllocateCommandBuffers(d,&ca,&cb));
    }
    void allocate(Buffer& dst,VkDeviceSize size,VkFlags usage,VkFlags flags){
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=size;bi.usage=usage;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateBuffer(d,&bi,nullptr,&dst.b));
        VkMemoryRequirements req;vkGetBufferMemoryRequirements(d,dst.b,&req);
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(physical,&props);
        VkFlags preferred=flags;
        if(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)preferred|=VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for(auto wanted:{preferred,flags})for(uint i=0;i<props.memoryTypeCount;++i){
            if((req.memoryTypeBits&(1u<<i)) && (props.memoryTypes[i].propertyFlags&wanted)==wanted){
                VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                ai.allocationSize=req.size;ai.memoryTypeIndex=i;
                check(vkAllocateMemory(d,&ai,nullptr,&dst.mem));
                check(vkBindBufferMemory(d,dst.b,dst.mem,0));return;
            }
        }
        throw runtime_error("No suitable Vulkan memory");
    }
    void reserve(VkDeviceSize size){
        if(size<=capacity)return;
        if(size>limit)throw runtime_error("Tile exceeds Vulkan storage range");
        if(mapped){vkUnmapMemory(d,stage.mem);mapped=nullptr;}
        stage.release(d);data.release(d);capacity=0;
        VkFlags copy=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        allocate(stage,size,copy,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        allocate(data,size,copy|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkMapMemory(d,stage.mem,0,size,0,&mapped));
        VkDescriptorBufferInfo info{data.b,0,size};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet=set;wr.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;wr.descriptorCount=1;wr.pBufferInfo=&info;
        vkUpdateDescriptorSets(d,1,&wr,0,nullptr);capacity=size;
    }
    void barrier(VkFlags src,VkFlags dst,VkFlags a,VkFlags b){
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask=a;mb.dstAccessMask=b;
        vkCmdPipelineBarrier(cb,src,dst,0,1,&mb,0,nullptr,0,nullptr);
    }
    void run(float* host,int total,int start,int rgb,const vector<Params>& passes){
        reserve(4ull*total);
        VkBufferCopy blocks[2]={{0,0,4ull*rgb},{4ull*start,4ull*start,4ull*(total-start)}};
        memcpy(mapped,host,blocks[0].size);
        memcpy(static_cast<float*>(mapped)+start,host+start,blocks[1].size);
        check(vkResetCommandBuffer(cb,0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(cb,&begin));
        vkCmdCopyBuffer(cb,stage.b,data.b,blocks[1].size?2:1,blocks);
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
        constexpr auto rw=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        barrier(transfer,compute,VK_ACCESS_TRANSFER_WRITE_BIT,rw);
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        for(const auto& p:passes){
            vkCmdPushConstants(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
            vkCmdDispatch(cb,(p.w*p.h+127)/128,1,1);
            if(&p!=&passes.back())barrier(compute,compute,rw,rw);
        }
        barrier(compute,transfer,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        vkCmdCopyBuffer(cb,data.b,stage.b,1,blocks);
        barrier(transfer,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
        check(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cb;
        check(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        check(vkQueueWaitIdle(queue));
        memcpy(host,mapped,blocks[0].size);
    }
    void crystal(void* host,VkDeviceSize bytes,const CrystalPush& push,const uint32_t groups[2][3]){
        if(!crystalPasses[0])throw runtime_error("Vulkan device lacks 64-bit integers, doubles or int64 atomics");
        reserve(bytes);
        memcpy(mapped,host,bytes);
        check(vkResetCommandBuffer(cb,0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(cb,&begin));
        VkBufferCopy all{0,0,bytes};
        vkCmdCopyBuffer(cb,stage.b,data.b,1,&all);
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
        constexpr auto rw=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        barrier(transfer,compute,VK_ACCESS_TRANSFER_WRITE_BIT,rw);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        vkCmdPushConstants(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);
        for(int pass=0;pass<2;++pass){
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,crystalPasses[pass]);
            vkCmdDispatch(cb,groups[pass][0],groups[pass][1],groups[pass][2]);
            barrier(compute,pass?transfer:compute,rw,pass?VK_ACCESS_TRANSFER_READ_BIT:rw);
        }
        vkCmdCopyBuffer(cb,data.b,stage.b,1,&all);
        barrier(transfer,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
        check(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cb;
        check(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        check(vkQueueWaitIdle(queue));
        memcpy(host,mapped,bytes);
    }
};
mutex renderLock;
unique_ptr<GPU>& holder(){
    static unique_ptr<GPU> state;
    return state;
}
// Callers hold renderLock.
GPU& gpu(){
    static string error;
    auto& g=holder();
    if(!error.empty())throw runtime_error(error);
    if(!g){
        try{
            auto result=make_unique<GPU>();
            result->init();
            g=move(result);
        }catch(const exception& e){error=e.what();throw;}
    }
    return *g;
}
}
std::string deviceName(bool hardware){
    std::lock_guard lock(renderLock);
    auto& g=gpu();
    if(hardware && g.software)return "CPU / C++20";
    return (g.software?"Vulkan software / ":"Vulkan / ")+g.name;
}
void dispatch(float* host,int total,int start,int rgb,const std::vector<Params>& passes){
    std::lock_guard lock(renderLock);
    gpu().run(host,total,start,rgb,passes);
}
void crystalDispatch(void* host,size_t bytes,const CrystalPush& push,uint32_t cellsX,uint32_t cellsY,uint32_t width,
                     uint32_t height){
    // crystal.comp pass 0: 8 x 8 invocations of BLOCK x BLOCK (4 x 4) cell columns each.
    const uint32_t groups[2][3]={{(cellsX+31)/32,(cellsY+31)/32,1},{(width+7)/8,(height+7)/8,1}};
    std::lock_guard lock(renderLock);
    gpu().crystal(host,bytes,push,groups);
}
