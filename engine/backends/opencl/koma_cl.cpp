#include "koma_cl.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace koma::compute {
namespace {
#define KOMA_CL_FUNCS(F) \
    F(GetPlatformIDs) F(GetDeviceIDs) F(GetDeviceInfo) F(CreateContext) F(ReleaseContext) \
    F(CreateCommandQueue) F(ReleaseCommandQueue) F(CreateProgramWithSource) F(BuildProgram) \
    F(GetProgramBuildInfo) F(ReleaseProgram) F(CreateKernel) F(ReleaseKernel) F(SetKernelArg) \
    F(CreateBuffer) F(CreateImage) F(ReleaseMemObject) F(EnqueueReadBuffer) F(EnqueueCopyBuffer) \
    F(EnqueueNDRangeKernel) F(Finish)

struct Runtime {
#ifdef _WIN32
    // Always use the system ICD loader, never a DLL from a photo directory.
    HMODULE dll=LoadLibraryExW(L"OpenCL.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
#define KOMA_BIND(fn) decltype(&::cl##fn) fn= dll ? reinterpret_cast<decltype(&::cl##fn)>(GetProcAddress(dll,"cl" #fn)) : nullptr;
#else
#define KOMA_BIND(fn) decltype(&::cl##fn) fn=&::cl##fn;
#endif
    KOMA_CL_FUNCS(KOMA_BIND)
#undef KOMA_BIND
    Runtime() {
#define KOMA_REQUIRED(fn) if (!fn) throw std::runtime_error("OpenCL 1.2 unavailable (cl" #fn ")");
        KOMA_CL_FUNCS(KOMA_REQUIRED)
#undef KOMA_REQUIRED
    }
};

Runtime& api() { static Runtime functions; return functions; }

void check(cl_int rc,const char* op) {
    if (rc!=CL_SUCCESS) throw std::runtime_error(std::string("OpenCL ") + op + " failed (" + std::to_string(rc) + ")");
}

template<class T> T info(cl_device_id device,cl_device_info key) {
    T v{};
    check(api().GetDeviceInfo(device,key,sizeof(v),&v,nullptr),"device capabilities");
    return v;
}
std::string deviceName(cl_device_id d) {
    size_t n=0;
    check(api().GetDeviceInfo(d,CL_DEVICE_NAME,0,nullptr,&n),"device name");
    std::vector<char> value(n+1);
    check(api().GetDeviceInfo(d,CL_DEVICE_NAME,n,value.data(),nullptr),"device name");
    return value.data();
}

std::vector<cl_device_id> candidates(const std::string& preferred) {
    auto& cl=api();
    cl_uint count=0;
    check(cl.GetPlatformIDs(0,nullptr,&count),"platform discovery");
    std::vector<cl_platform_id> platforms(count);
    if (count) check(cl.GetPlatformIDs(count,platforms.data(),nullptr),"platform list");
    std::vector<cl_device_id> devices;
    for (auto platform:platforms) {
        cl_uint n=0;
        if (cl.GetDeviceIDs(platform,CL_DEVICE_TYPE_ALL,0,nullptr,&n)!=CL_SUCCESS || !n) continue;
        std::vector<cl_device_id> ids(n);
        if (cl.GetDeviceIDs(platform,CL_DEVICE_TYPE_ALL,n,ids.data(),nullptr)!=CL_SUCCESS) continue;
        for (auto d:ids) {
            if (!info<cl_bool>(d,CL_DEVICE_AVAILABLE) || !info<cl_bool>(d,CL_DEVICE_IMAGE_SUPPORT) ||
                !info<cl_bool>(d,CL_DEVICE_COMPILER_AVAILABLE)) continue;
            if (preferred.empty() || deviceName(d).find(preferred)!=std::string::npos) devices.push_back(d);
        }
    }
    auto score=[](cl_device_id d) {
        return (info<cl_device_type>(d,CL_DEVICE_TYPE) & CL_DEVICE_TYPE_GPU) ?
            (info<cl_bool>(d,CL_DEVICE_HOST_UNIFIED_MEMORY) ? 1 : 2) : 0;
    };
    std::stable_sort(devices.begin(),devices.end(),[&](auto a,auto b){return score(a)>score(b);});
    return devices;
}
Memory own(cl_mem handle,cl_int rc) {
    check(rc,"memory allocation");
    if (!handle) throw std::bad_alloc();
    return Memory(handle,[](cl_mem m){api().ReleaseMemObject(m);});
}
} // namespace

Device::Device(const std::string& shader, const std::string& preferred) {
    std::ifstream stream(std::filesystem::u8path(shader),std::ios::binary);
    if (!stream) throw std::runtime_error("Missing OpenCL film shader");
    const std::string source{std::istreambuf_iterator<char>(stream),{}};
    std::string error;
    for (auto id:candidates(preferred)) {
        try { initialize(id,source); return; }
        catch (const std::exception& e) { close(); error+=deviceName(id)+": "+e.what()+"\n"; }
    }
    throw std::runtime_error(error.empty()?"No compatible OpenCL device":error);
}
void Device::initialize(cl_device_id device, const std::string& source) {
    auto& cl=api();
    cl_int err=0;
    context_=cl.CreateContext(nullptr,1,&device,nullptr,nullptr,&err);
    check(err,"context");
    queue_=cl.CreateCommandQueue(context_,device,0,&err);
    check(err,"command queue");
    const char* src=source.c_str();
    program_=cl.CreateProgramWithSource(context_,1,&src,nullptr,&err);
    check(err,"program");
    err=cl.BuildProgram(program_,1,&device,"-cl-std=CL1.2 -cl-single-precision-constant",nullptr,nullptr);
    if (err!=CL_SUCCESS) {
        size_t n=0;
        cl.GetProgramBuildInfo(program_,device,CL_PROGRAM_BUILD_LOG,0,nullptr,&n);
        std::vector<char> log(n+1);
        if (n) cl.GetProgramBuildInfo(program_,device,CL_PROGRAM_BUILD_LOG,n,log.data(),nullptr);
        throw std::runtime_error("Shader build failed: "+std::string(log.data()));
    }
    name_=deviceName(device);
}

Device::~Device() { close(); }
void Device::close() {
    auto& cl=api();
    if (queue_) cl.Finish(queue_);
    for (auto& k:kernels_) if (k.second) cl.ReleaseKernel(k.second);
    kernels_.clear();
    if (program_) cl.ReleaseProgram(program_);
    if (queue_) cl.ReleaseCommandQueue(queue_);
    if (context_) cl.ReleaseContext(context_);
    program_=nullptr; queue_=nullptr; context_=nullptr;
}

Image Device::image(uint32_t w,uint32_t h,const float* data,bool half) {
    if (!w || !h || uint64_t(w)*h>150000000 || (half && data)) throw std::invalid_argument("Invalid GPU image");
    Image image{nullptr,w,h,half};
    image.data=data?bytes(data,image.bytes()):scratch(image.bytes());
    return image;
}
Memory Device::volume(uint32_t dim,const float* pixels) {
    cl_image_desc desc{};
    desc.image_type=CL_MEM_OBJECT_IMAGE3D;
    desc.image_width=desc.image_height=desc.image_depth=dim;
    const cl_image_format fmt{CL_RGBA,CL_FLOAT};
    cl_int rc=0;
    auto m=api().CreateImage(context_,CL_MEM_READ_ONLY|CL_MEM_COPY_HOST_PTR,&fmt,&desc,
                             const_cast<float*>(pixels),&rc);
    return own(m,rc);
}
Memory Device::scratch(size_t length) {
    cl_int rc=0;
    auto m=api().CreateBuffer(context_,CL_MEM_READ_WRITE,length,nullptr,&rc);
    return own(m,rc);
}
Memory Device::bytes(const void* data,size_t length) {
    if (!length || !data) throw std::invalid_argument("Empty GPU parameter buffer");
    cl_int rc=0;
    auto m=api().CreateBuffer(context_,CL_MEM_READ_ONLY|CL_MEM_COPY_HOST_PTR,length,const_cast<void*>(data),&rc);
    return own(m,rc);
}
void Device::copy(const Image& from, const Image& to) {
    if (from.w!=to.w || from.h!=to.h || from.half!=to.half) throw std::invalid_argument("Image copy mismatch");
    check(api().EnqueueCopyBuffer(queue_,from.data.get(),to.data.get(),0,0,from.bytes(),0,nullptr,nullptr),"image copy");
}
void Device::read(const Image& from, float* pixels) {
    if (!pixels) return;
    if (from.half || !from.data) throw std::logic_error("Invalid readback");
    check(api().EnqueueReadBuffer(queue_,from.data.get(),CL_TRUE,0,from.bytes(),pixels,0,nullptr,nullptr),"readback");
}
void Device::finish() { check(api().Finish(queue_),"finish"); }
cl_kernel Device::lookup(const char* name) {
    auto& kernel=kernels_[name];
    if (!kernel) {
        cl_int rc=0;
        kernel=api().CreateKernel(program_,name,&rc);
        check(rc,name);
    }
    return kernel;
}
void Device::bind(cl_kernel kernel,cl_uint index,const void* data,size_t length) {
    check(api().SetKernelArg(kernel,index,length,data),"kernel argument");
}
void Device::enqueue(cl_kernel kernel,uint32_t w,uint32_t h) {
    const size_t size[2]={w,h};
    check(api().EnqueueNDRangeKernel(queue_,kernel,2,nullptr,size,nullptr,0,nullptr,nullptr),"dispatch");
}
} // namespace koma::compute
