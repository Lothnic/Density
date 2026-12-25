#include "gpu.h"
#include <vulkan/vulkan.h>
#include "shader.h"
#include "crystal_shader.h"
#include "blur_comp.h"
#include "bytes_comp.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#ifdef __linux__
#include <sys/mman.h>
#endif
namespace {
using namespace std;
bool lost=false;  // VK_ERROR_DEVICE_LOST seen: gpu() builds a new device next time
int pretend=0;    // dispatches still to be lost on purpose (loseDevice)
void check(VkResult r){
    lost|=r==VK_ERROR_DEVICE_LOST;
    if(r==VK_ERROR_DEVICE_LOST)throw CardLost();
    if(r==VK_ERROR_OUT_OF_DEVICE_MEMORY)throw runtime_error("The graphics card has no memory left. Close other programs that use it and try again.");
    if(r!=VK_SUCCESS)throw runtime_error("Vulkan status "+to_string(r));
}
struct Buffer {
    VkBuffer b{}; VkDeviceMemory mem{};
    void release(VkDevice d){
        vkDestroyBuffer(d,b,nullptr);vkFreeMemory(d,mem,nullptr);*this={};
    }
};
// A buffer grown on demand and kept between frames.
struct Sized {
    Buffer buf;
    VkDeviceSize size{};
};
struct GPU {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice d{};
    VkQueue queue{};
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkShaderModule crystalModule{};
    VkPipeline crystalPasses[3]{};  // crystal.comp cell, exact and scan passes; null without 64-bit support
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkCommandPool commands{};
    VkCommandBuffer cb{};
    Buffer stage,data;
    void* mapped{};
    VkDeviceSize capacity{};
    uint limit{},shared{};
    VkDeviceSize heap{};
    VkDeviceSize align{};
    string name;
    bool software=true;
    bool interrupts=false;  // a dispatch, to draw the screen
    // Device-resident frames (GpuFrame): one set layout of four storage buffers, 128 bytes of push
    // constants, pipelines cached by SPIR-V pointer, descriptor sets from a pool reset every frame.
    VkDescriptorSetLayout frameSetLayout{};
    VkPipelineLayout frameLayout{};
    VkDescriptorPool framePool{};
    unordered_map<const uint32_t*,VkPipeline> pipelines;
    Sized host,rgb[2],luma,aux,scratch;
    void* hostMapped{};
    ~GPU(){
        if(d){
            vkDeviceWaitIdle(d);
            if(mapped)vkUnmapMemory(d,stage.mem);
            stage.release(d);data.release(d);
            if(hostMapped)vkUnmapMemory(d,host.buf.mem);
            for(Sized* b:{&host,&rgb[0],&rgb[1],&luma,&aux,&scratch})b->buf.release(d);
            for(auto& [code,p]:pipelines)vkDestroyPipeline(d,p,nullptr);
            for(auto& s:shapes)vkDestroyPipeline(d,s.p,nullptr);
            vkDestroyPipelineLayout(d,frameLayout,nullptr);
            vkDestroyDescriptorSetLayout(d,frameSetLayout,nullptr);
            vkDestroyDescriptorPool(d,framePool,nullptr);
            vkDestroyCommandPool(d,commands,nullptr);
            vkDestroyDescriptorPool(d,pool,nullptr);
            for(auto p:crystalPasses)vkDestroyPipeline(d,p,nullptr);
            vkDestroyShaderModule(d,crystalModule,nullptr);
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
                // Rather a queue without graphics: NVIDIA's cards are as quick on both, and on AMD's the program's own
                // frames get past a dispatch there (5 ms instead of 110), as long as no other program draws.
                int score=(cpu?0:(pr.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?20:10))+!(queues[j].queueFlags&VK_QUEUE_GRAPHICS_BIT);
                if(score>best){
                    physical=pd;family=j;best=score;name=pr.deviceName;
                    limit=pr.limits.maxStorageBufferRange;shared=pr.limits.maxComputeSharedMemorySize;software=cpu;
                    interrupts=cpu||pr.vendorID==0x10de;
                    align=pr.limits.minStorageBufferOffsetAlignment;
                }
            }
        }
        if(!physical)throw runtime_error("No Vulkan compute queue");
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(physical,&memory);
        for(uint i=0;i<memory.memoryHeapCount;++i)
            if(memory.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)heap=max(heap,memory.memoryHeaps[i].size);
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
        VkComputePipelineCreateInfo pi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pi.layout=layout;
        pi.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pi.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pi.stage.pName="main";
        if(crystal){
            sh.codeSize=sizeof(crystalCode);sh.pCode=crystalCode;
            check(vkCreateShaderModule(d,&sh,nullptr,&crystalModule));
            pi.stage.module=crystalModule;
            for(int pass=0;pass<3;++pass){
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
        VkDescriptorSetLayoutBinding frame[4];
        for(uint i=0;i<4;++i)frame[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        si.bindingCount=4;si.pBindings=frame;
        check(vkCreateDescriptorSetLayout(d,&si,nullptr,&frameSetLayout));
        range.size=128;
        li.pSetLayouts=&frameSetLayout;
        check(vkCreatePipelineLayout(d,&li,nullptr,&frameLayout));
        // ponytail: 256 sets per frame (one per pass); grow the pool when a graph queues more.
        VkDescriptorPoolSize frameSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1024};
        info.maxSets=256;info.pPoolSizes=&frameSize;
        check(vkCreateDescriptorPool(d,&info,nullptr,&framePool));
    }
    VkPipeline pipeline(const uint32_t* code,size_t bytes){
        VkPipeline& p=pipelines[code];
        if(!p)p=build(code,bytes,nullptr);
        return p;
    }
    VkPipeline build(const uint32_t* code,size_t bytes,const VkSpecializationInfo* spec){
        VkPipeline p{};
        VkShaderModuleCreateInfo sh{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sh.codeSize=bytes;sh.pCode=code;
        VkShaderModule m{};
        check(vkCreateShaderModule(d,&sh,nullptr,&m));
        VkComputePipelineCreateInfo pi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pi.layout=frameLayout;
        pi.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pi.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pi.stage.module=m;pi.stage.pName="main";pi.stage.pSpecializationInfo=spec;
        VkResult r=vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&pi,nullptr,&p);
        vkDestroyShaderModule(d,m,nullptr);
        check(r);
        return p;
    }
    // blur.comp's shapes: pixels along the line x neighbouring lines, always 128 in all.
    struct Shape {int wide,radius;VkPipeline p;};
    Shape shapes[3]{{1,512,{}},{8,64,{}},{4,128,{}}};
    // The fastest pass for a film blur, measured on an RTX 4060 (docs/performance.md); null: film.comp's own,
    // which wins on columns up to radius 9.
    const Shape* blur(int op,int radius){
        if(op!=1 && (op!=2 || radius<10))return nullptr;
        const auto fits=[&](const Shape& s){return radius<=s.radius && 4u*(3*s.wide*(128/s.wide+2*s.radius)+s.radius+1)<=shared;};
        Shape& s=op==1?shapes[0]:fits(shapes[1])?shapes[1]:fits(shapes[2])?shapes[2]:shapes[0];
        if(!s.p){
            const int values[3]={s.wide,128/s.wide,s.radius};
            const VkSpecializationMapEntry entries[3]={{0,0,4},{1,4,4},{2,8,4}};
            const VkSpecializationInfo spec{3,entries,sizeof values,values};
            s.p=build(blur_comp,sizeof blur_comp,&spec);
        }
        return &s;
    }
    // ponytail: buffers only grow (a 24 MP export keeps ~1 GB of device memory until exit).
    void grow(Sized& s,VkDeviceSize size,VkFlags usage,VkFlags flags){
        if(size<=s.size)return;
        if(&s==&host && hostMapped){vkUnmapMemory(d,host.buf.mem);hostMapped=nullptr;}
        s.buf.release(d);s.size=0;
        allocate(s.buf,size,usage,flags);s.size=size;
        if(&s==&host)check(vkMapMemory(d,host.buf.mem,0,size,0,&hostMapped));
    }
    VkDescriptorSet bind(initializer_list<VkDescriptorBufferInfo> buffers){
        for(auto& b:buffers)if(b.range>limit)throw runtime_error("Frame exceeds Vulkan storage range");
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=framePool;ai.descriptorSetCount=1;ai.pSetLayouts=&frameSetLayout;
        VkDescriptorSet s{};
        check(vkAllocateDescriptorSets(d,&ai,&s));
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet=s;wr.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;wr.descriptorCount=uint(buffers.size());
        wr.pBufferInfo=buffers.begin();
        vkUpdateDescriptorSets(d,1,&wr,0,nullptr);
        return s;
    }
    void full(){
        barrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_WRITE_BIT,
                VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT);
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
    void crystal(void* host,VkDeviceSize bytes,const CrystalPush& push,const uint32_t groups[3][3]){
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
        for(int pass=0;pass<3;++pass){
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,crystalPasses[pass]);
            vkCmdDispatch(cb,groups[pass][0],groups[pass][1],groups[pass][2]);
            barrier(compute,pass==2?transfer:compute,rw,pass==2?VK_ACCESS_TRANSFER_READ_BIT:rw);
        }
        vkCmdCopyBuffer(cb,data.b,stage.b,1,&all);
        barrier(transfer,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
        check(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cb;
        check(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        check(vkQueueWaitIdle(queue));
        if(pretend && pretend--)check(VK_ERROR_DEVICE_LOST);
        memcpy(host,mapped,bytes);
    }
};
// memcpy on several cores from 4 MB on: a 24 MP frame is up to 288 MB.
void copyBytes(void* to,const void* from,size_t n){
    constexpr size_t part=1<<20;
    const long parts=long((n+part-1)/part);
    #pragma omp parallel for if(n>=4*part)
    for(long i=0;i<parts;++i)
        memcpy(static_cast<char*>(to)+i*part,static_cast<const char*>(from)+i*part,min(part,n-size_t(i)*part));
}
mutex renderLock;
unique_ptr<GPU>& holder(){
    static unique_ptr<GPU> state;
    return state;
}
// Callers hold renderLock.
GPU& gpu(){
    static string error;
    static bool worked=false;  // a card that was there comes back: only a computer without one is told so for good
    auto& g=holder();
    if(!error.empty())throw runtime_error(error);
    if(lost)g.reset(),lost=false;
    if(!g){
        try{
            auto result=make_unique<GPU>();
            result->init();
            g=move(result);
            worked=true;
            // Let go of it before the driver cleans up after itself: what ends first at exit is what was announced last.
            static const int tidy=atexit([]{lock_guard lock(renderLock);holder().reset();});
            (void)tidy;
        }catch(const exception& e){
            if(worked){lost=true;throw CardLost();}  // refused after a loss, whatever reason the driver gives
            error=e.what();throw;
        }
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
void crystalDispatch(void* host,size_t bytes,const CrystalPush& push,uint32_t cellsX,uint32_t cellsY,uint32_t cellsZ,uint32_t width,
                     uint32_t height){
    // crystal.comp pass 0: 8 x 8 invocations of one cell each, a slice per um of depth over all layers.
    const uint32_t groups[3][3]={{(cellsX+7)/8,(cellsY+7)/8,cellsZ},{uint32_t(push.room+63)/64,1,1},{(width+7)/8,(height+7)/8,1}};
    std::lock_guard lock(renderLock);
    // Drivers can lose the card through no fault of ours (NVIDIA's did twice in a day of constant developing). Nothing is
    // written to `host` before the end, so the same tile starts again on a new device, up to 5 times in 3 seconds.
    bool down=false;
    for(int again=0;;++again){
        try{return gpu().crystal(host,bytes,push,groups);}
        catch(const std::runtime_error&){
            down|=lost;
            if(!down)throw;
            if(again==4)throw CardLost();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200<<again));
    }
}
double longestDispatch(){
    std::lock_guard lock(renderLock);
    return holder() && holder()->interrupts?.14:.04;
}
void loseDevice(int times){
    std::lock_guard lock(renderLock);
    pretend=times;
}

GpuFrame::GpuFrame(Image& host,const Image* source,const Rgb8* bytes):host(host),src(source),src8(bytes){
    std::lock_guard lock(renderLock);
    limit=gpu().limit,heap=gpu().heap;
}
void GpuFrame::pass(Pass p){ops.push_back({std::move(p)});}
void GpuFrame::film(std::vector<float> tables,int off,std::vector<Tile> tiles){
    ops.push_back({{filmCode,sizeof(filmCode),{},{},std::move(tables)},std::move(tiles),off});
}
void GpuFrame::finish(Rgb8* out){
    using namespace std;
    if(ops.empty()){
        if(out)*out=src8?*src8:toRgb8(src?*src:host);
        else if(src8)host=toImage(*src8);
        else if(src)host=*src;
        src=nullptr,src8=nullptr;
        return;
    }
    const int w=width(),h=height();
    const Image& in=src?*src:host;
    const VkDeviceSize px=VkDeviceSize(w)*h,rgb=12*px,lum=4*px,packed=(3*px+3)/4*4;
    // 8-bit ends: a pass that unpacks the uploaded bytes comes first, one that packs the result last.
    const auto convert=[&](int mode,vector<float> table){
        const uint groups=uint((packed/4+127)/128),row=min(groups,uint(1024));
        const struct{int mode,n,groups;} push{mode,int(3*px),int(row)};
        const auto* b=reinterpret_cast<const uint8_t*>(&push);
        return Op{Pass{bytes_comp,sizeof bytes_comp,{b,b+sizeof push},{row,(groups+row-1)/row,1},std::move(table),mode==1},{}};
    };
    if(src8){
        vector<float> level(256);
        for(int i=0;i<256;++i)level[size_t(i)]=float(i)/255.f;
        ops.insert(ops.begin(),convert(0,std::move(level)));
    }
    if(out)ops.push_back(convert(1,{}));
    const VkDeviceSize inBytes=src8?packed:rgb,outBytes=out?packed:rgb,frame=max(inBytes,outBytes);
    lock_guard lock(renderLock);
    GPU& g=gpu();
    const bool lumaIn=!src8 && !in.luma.empty();
    bool lumaOut=false;
    // Staging holds the frame, its luma, then each op's tables; passes read theirs from aux, the film
    // stage from its scratch buffer after the tile planes.
    const VkDeviceSize align=max<VkDeviceSize>(16,g.align);
    auto up=[&](VkDeviceSize v){return (v+align-1)/align*align;};
    vector<VkDeviceSize> at,dst;
    VkDeviceSize end=frame+lum,auxEnd=0,scratchEnd=0;
    for(const auto& op:ops){
        const VkDeviceSize bytes=4*op.pass.payload().size();
        end=up(end);at.push_back(end);end+=bytes;
        if(op.tiles.empty()){auxEnd=up(auxEnd);dst.push_back(auxEnd);auxEnd+=max<VkDeviceSize>(bytes,4);}
        else {dst.push_back(4ull*op.off);scratchEnd=max<VkDeviceSize>(scratchEnd,4ull*op.off+bytes);}
    }
    constexpr VkFlags copy=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    constexpr VkFlags device=copy|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    g.grow(g.host,end,copy,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    for(Sized* b:{&g.rgb[0],&g.rgb[1]})g.grow(*b,rgb,device,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    g.grow(g.luma,lum,device,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    g.grow(g.aux,max<VkDeviceSize>(auxEnd,16),device,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(scratchEnd)g.grow(g.scratch,scratchEnd,device,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    char* m=static_cast<char*>(g.hostMapped);
    if(src8)copyBytes(m,src8->data.data(),3*px);
    else copyBytes(m,in.data.data(),rgb);
    if(lumaIn)copyBytes(m+frame,in.luma.data(),lum);
    for(size_t i=0;i<ops.size();++i){
        const auto& data=ops[i].pass.payload();
        if(!data.empty())memcpy(m+at[i],data.data(),4*data.size());
    }

    check(vkResetDescriptorPool(g.d,g.framePool,0));
    check(vkResetCommandBuffer(g.cb,0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(g.cb,&begin));
    auto copyBuf=[&](VkBuffer a,VkBuffer b,VkDeviceSize from,VkDeviceSize to,VkDeviceSize n){
        VkBufferCopy c{from,to,n};
        if(n)vkCmdCopyBuffer(g.cb,a,b,1,&c);
    };
    copyBuf(g.host.buf.b,g.rgb[src8?1:0].buf.b,0,0,inBytes);
    if(lumaIn)copyBuf(g.host.buf.b,g.luma.buf.b,frame,0,lum);
    for(size_t i=0;i<ops.size();++i)
        copyBuf(g.host.buf.b,ops[i].tiles.empty()?g.aux.buf.b:g.scratch.buf.b,at[i],dst[i],4*ops[i].pass.payload().size());
    g.full();
    int cur=0;
    for(size_t i=0;i<ops.size();++i){
        const Op& op=ops[i];
        const Pass& p=op.pass;
        vkCmdBindPipeline(g.cb,VK_PIPELINE_BIND_POINT_COMPUTE,g.pipeline(p.code,p.bytes));
        if(op.tiles.empty()){
            VkDescriptorSet set=g.bind({{g.rgb[cur].buf.b,0,rgb},{g.rgb[1-cur].buf.b,0,rgb},{g.luma.buf.b,0,lum},
                                        {g.aux.buf.b,dst[i],max<VkDeviceSize>(4*p.payload().size(),4)}});
            vkCmdBindDescriptorSets(g.cb,VK_PIPELINE_BIND_POINT_COMPUTE,g.frameLayout,0,1,&set,0,nullptr);
            if(!p.push.empty())
                vkCmdPushConstants(g.cb,g.frameLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,uint(p.push.size()),p.push.data());
            vkCmdDispatch(g.cb,p.groups[0],p.groups[1],p.groups[2]);
            g.full();
            cur^=p.swap;
            lumaOut|=p.luma;
            continue;
        }
        VkDescriptorSet set=g.bind({{g.scratch.buf.b,0,scratchEnd}});
        vkCmdBindDescriptorSets(g.cb,VK_PIPELINE_BIND_POINT_COMPUTE,g.frameLayout,0,1,&set,0,nullptr);
        vector<VkBufferCopy> rows;
        const VkPipeline pixels=g.pipeline(p.code,p.bytes);
        for(const Tile& t:op.tiles){
            rows.clear();
            if(t.W==w)rows.push_back({12ull*size_t(t.y0)*w,0,12ull*w*t.H});
            else for(int j=0;j<t.H;++j)rows.push_back({12ull*(size_t(t.y0+j)*w+t.x0),12ull*j*t.W,12ull*t.W});
            vkCmdCopyBuffer(g.cb,g.rgb[cur].buf.b,g.scratch.buf.b,uint(rows.size()),rows.data());
            g.full();
            for(const Params& q:t.passes){
                vkCmdPushConstants(g.cb,g.frameLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(q),&q);
                if(const auto* s=g.blur(q.op,q.radius)){
                    const int length=q.op==1?q.w:q.h,lines=q.op==1?q.h:q.w,along=128/s->wide;
                    vkCmdBindPipeline(g.cb,VK_PIPELINE_BIND_POINT_COMPUTE,s->p);
                    vkCmdDispatch(g.cb,uint((lines+s->wide-1)/s->wide),uint((length+along-1)/along),1);
                } else {
                    vkCmdBindPipeline(g.cb,VK_PIPELINE_BIND_POINT_COMPUTE,pixels);
                    vkCmdDispatch(g.cb,(q.w*q.h+127)/128,1,1);
                }
                g.full();
            }
            rows.clear();
            if(t.W==w)rows.push_back({12ull*size_t(t.y-t.y0)*w,12ull*size_t(t.y)*w,12ull*w*t.th});
            else for(int j=0;j<t.th;++j)
                rows.push_back({12ull*((t.y-t.y0+j)*t.W+t.x-t.x0),12ull*(size_t(t.y+j)*w+t.x),12ull*t.tw});
            vkCmdCopyBuffer(g.cb,g.scratch.buf.b,g.rgb[1-cur].buf.b,uint(rows.size()),rows.data());
            g.full();
        }
        cur^=1;
    }
    copyBuf(g.rgb[cur].buf.b,g.host.buf.b,0,0,outBytes);
    lumaOut&=!out;
    if(lumaOut)copyBuf(g.luma.buf.b,g.host.buf.b,0,frame,lum);
    for(size_t i=0;i<ops.size();++i)if(auto* state=ops[i].pass.feedback)
        copyBuf(g.aux.buf.b,g.host.buf.b,dst[i],at[i],4*state->size());
    g.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT);
    check(vkEndCommandBuffer(g.cb));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1;submit.pCommandBuffers=&g.cb;
    check(vkQueueSubmit(g.queue,1,&submit,VK_NULL_HANDLE));
    check(vkQueueWaitIdle(g.queue));
    if(out){
        out->width=w,out->height=h;
        out->data.resize(3*px);
        copyBytes(out->data.data(),m,3*px);
    } else if(src || src8){
        host.width=w,host.height=h,host.redevelop=src?src->redevelop:src8->redevelop;
        // A new frame, written once by the copy (no zero fill). A frame past glibc's mmap threshold
        // (setupRendering: 128 MB, a 24 MP export) is fresh pages each time: 4 KB faults cost more
        // than the copy (~200 ms at 24 MP), so it takes transparent huge pages.
        host.data.reserve(3*px);
#ifdef __linux__
        const uintptr_t a=(reinterpret_cast<uintptr_t>(host.data.data())+(1<<21)-1)&~uintptr_t((1<<21)-1);
        const uintptr_t b=(reinterpret_cast<uintptr_t>(host.data.data()+3*px))&~uintptr_t((1<<21)-1);
        if(rgb>=(VkDeviceSize(128)<<20) && b>a)madvise(reinterpret_cast<void*>(a),b-a,MADV_HUGEPAGE);
#endif
        // Fault them in on every core; assign() then only copies.
        volatile char* page=reinterpret_cast<char*>(host.data.data());
        #pragma omp parallel for if(rgb>=(VkDeviceSize(16)<<20))
        for(long i=0;i<long(rgb/4096);++i)page[size_t(i)*4096]=0;
        host.data.assign(reinterpret_cast<const float*>(m),reinterpret_cast<const float*>(m)+3*px);
        if(!lumaOut && src)host.luma=src->luma;
    } else copyBytes(host.data.data(),m,rgb);
    src=nullptr,src8=nullptr;
    if(lumaOut)host.luma.assign(reinterpret_cast<const float*>(m+frame),reinterpret_cast<const float*>(m+frame)+px);
    // Commit only after the image is complete; a failed frame can retry with the previous charge.
    for(size_t i=0;i<ops.size();++i)if(auto* state=ops[i].pass.feedback)
        memcpy(state->data(),m+at[i],4*state->size());
    ops.clear();
}
