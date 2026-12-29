#pragma once

#define CL_TARGET_OPENCL_VERSION 120
#ifdef __APPLE__
#define CL_SILENCE_DEPRECATION
#include <OpenCL/opencl.h>
#else
#include <CL/cl.h>
#endif
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <type_traits>

namespace koma::compute {

using Memory=std::shared_ptr<std::remove_pointer_t<cl_mem>>;
struct Image {
    Memory data;
    uint32_t w=0, h=0;
    bool half=false;
    size_t bytes() const { return size_t(w)*h*(half?8:16); }
};

// A single in-order queue belongs to one renderer. Arguments are captured at
// enqueue time, so temporary buffers can be released after dispatch.
class Device {
public:
    Device(const std::string& shader, const std::string& preferred);
    ~Device();
    Device(const Device&)=delete;
    Device& operator=(const Device&)=delete;
    const std::string& name() const { return name_; }
    Image image(uint32_t w, uint32_t h, const float* pixels=nullptr, bool half=false);
    Memory scratch(size_t length);
    Memory volume(uint32_t dim, const float* pixels);
    Memory bytes(const void* data, size_t length);
    template<class T> Memory params(const T& p) {
        static_assert(std::is_trivially_copyable_v<T>);
        return bytes(&p,sizeof(p));
    }
    void copy(const Image& from, const Image& to);
    void read(const Image& from, float* pixels);
    void finish();

    template<class... Args> void run(const char* name, uint32_t w, uint32_t h, uint32_t flags, const Args&... args) {
        auto kernel=lookup(name);
        cl_uint index=0;
        (set(kernel,index,args),...);
        set(kernel,index,flags);
        enqueue(kernel,w,h);
    }

private:
    void close();
    void initialize(cl_device_id id, const std::string& source);
    cl_kernel lookup(const char* name);
    void enqueue(cl_kernel kernel,uint32_t w,uint32_t h);
    static void bind(cl_kernel kernel,cl_uint index,const void* data,size_t length);
    static void set(cl_kernel kernel,cl_uint& index,const Image& texture) {
        set(kernel,index,texture.data);
        const cl_uint extent[]={texture.w,texture.h,cl_uint(texture.half),0};
        bind(kernel,index++,extent,sizeof(extent));
    }
    static void set(cl_kernel kernel,cl_uint& index,const Memory& buffer) {
        cl_mem handle=buffer.get();
        bind(kernel,index++,&handle,sizeof(handle));
    }
    template<class T> static void set(cl_kernel kernel,cl_uint& index,const T& data) {
        static_assert(std::is_trivially_copyable_v<T>);
        bind(kernel,index++,&data,sizeof(data));
    }
    cl_context context_=nullptr;
    cl_program program_=nullptr;
    cl_command_queue queue_=nullptr;
    std::map<std::string,cl_kernel,std::less<>> kernels_;
    std::string name_;
};

} // namespace koma::compute
