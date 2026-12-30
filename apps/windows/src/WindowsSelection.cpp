#include "WindowsSession.hpp"
#include "koma_preview_color.hpp"
#include "koma_selection.hpp"
#include <wincrypt.h>
#include <zlib.h>
#ifdef KOMA_WINDOWS_SELECTION
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#endif

namespace koma::windows {
using namespace studio;
namespace {
#ifdef KOMA_WINDOWS_SELECTION
using namespace koma::selection;
constexpr int side=koma::selection::N;

Ort::Env& environment() {
    static Ort::Env env=[] {
        auto dll=installPath()/L"onnxruntime.dll";
        HMODULE module=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) throw std::runtime_error("无法载入本地识别引擎，请检查完整安装包和 Visual C++ 运行库");
        const auto factory=reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(module,"OrtGetApiBase"));
        auto api=factory?factory()->GetApi(ORT_API_VERSION):nullptr;
        if (!api) throw std::runtime_error("模型运行库版本不匹配");
        Ort::InitApi(api);
        Ort::Env result(ORT_LOGGING_LEVEL_ERROR,"Koma");
        result.DisableTelemetryEvents();
        return result;
    }();
    return env;
}

Plane predict(const Print<uint8_t>& source,bool sky) {
    Print<uint8_t> modelInput(side,side,rgb(0));
    modelInput.scale(source,{0,0,side,side},false);
    std::vector<float> input(3*side*side);
    int peak=sky?255:1;
    for (int i=0;i<side*side && peak<255;++i) for (int c=0;c<3;++c) peak=std::max(peak,int(modelInput.data[i*4+c]));
    for (int i=0;i<side*side;++i) for (int c=0;c<3;++c)
        input[c*side*side+i]=(modelInput.data[i*4+c]/float(peak)-average[c])/deviation[c];

    auto& env=environment();
    auto model=installPath()/L"models"/(sky?L"skyseg.onnx":L"u2netp.onnx");
    if (!fs::is_regular_file(model)) throw std::runtime_error("缺少选择模型，请检查应用的 models 目录");
    // One short-lived CPU session per uncached selection. The Studio retains
    // the packed mask, so switching photos does not pin model weights in RAM.
    Ort::SessionOptions opt;
    opt.SetIntraOpNumThreads(4);
    opt.SetInterOpNumThreads(1);
    opt.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);
    Ort::Session runner(env,model.c_str(),opt);
    Ort::AllocatorWithDefaultOptions alloc;
    auto in=runner.GetInputNameAllocated(0,alloc),out=runner.GetOutputNameAllocated(0,alloc);
    const char* inputName=in.get();
    const char* outputName=out.get();
    int64_t dims[]{1,3,side,side};
    auto mem=Ort::MemoryInfo::CreateCpu(OrtArenaAllocator,OrtMemTypeDefault);
    auto tensor=Ort::Value::CreateTensor<float>(mem,input.data(),input.size(),dims,4);
    auto values=runner.Run(Ort::RunOptions{nullptr},&inputName,&tensor,1,&outputName,1);
    auto info=values.at(0).GetTensorTypeAndShapeInfo();
    if (info.GetElementType()!=ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || info.GetElementCount()!=side*side)
        throw std::runtime_error("选择模型输出尺寸异常");
    const float* data=values[0].GetTensorData<float>();
    return Plane(data,data+side*side);
}
std::string selectionMask(const catalog::Photo& photo,bool sky,const std::function<bool()>& current) {
    auto image=decode(fs::u8path(photo.path),1600);
    if (!current()) return {};
    auto ev=cf_compute_scene_metering_ev_for_version(image.pixels.data(),image.width,image.height,image.raw,CF_RENDER_VERSION);
    OriginalPreview tone(image.raw,ev,CF_RENDER_VERSION);
    Print<uint8_t> preview(int(image.width),int(image.height),rgb(0));
    for (size_t i=0;i<image.pixels.size();i+=4) for(int c=0;c<3;++c)
        preview.data[i+c]=uint8_t(unit_sample(oetf_channel(ColorSpace::SRGB,tone.srgb_linear(image.pixels[i+c])))*255+.5f);
    image.pixels={};
    auto map=predict(preview,sky);
    if (!current()) return {};
    auto mask=refineMask(std::move(map),preview.data.data(),preview.w,preview.h,sky);
    Bytes pixels(mask.size());
    size_t solid=0;
    for (size_t i=0;i<mask.size();++i) {
        pixels[i]=uint8_t(unit_sample(mask[i])*255+.5f);
        solid+=pixels[i]>=128;
    }
    if (!current() || solid<std::max<size_t>(1,mask.size()/2000)) return {};
    uLongf n=compressBound(uLong(pixels.size()));
    Bytes packed(4+n);
    packed[0]=uint8_t(preview.w>>8); packed[1]=uint8_t(preview.w);
    packed[2]=uint8_t(preview.h>>8); packed[3]=uint8_t(preview.h);
    if (compress2(packed.data()+4,&n,pixels.data(),uLong(pixels.size()),6)!=Z_OK)
        throw std::runtime_error("蒙版压缩失败");
    DWORD size=0;
    const DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(packed.data(),4+n,flags,nullptr,&size)) throw std::runtime_error("蒙版过大");
    std::string encoded(size,'\0');
    if (!CryptBinaryToStringA(packed.data(),4+n,flags,encoded.data(),&size)) throw std::runtime_error("蒙版编码失败");
    encoded.resize(size);
    return encoded;
}
#endif
} // namespace

std::string agentSelection(const catalog::Photo& photo,bool sky) {
#ifdef KOMA_WINDOWS_SELECTION
    return selectionMask(photo,sky,[]{return true;});
#else
    (void)photo; (void)sky;
    return {};
#endif
}

void Session::selection(const Json& body) {
    auto ticket=tasks_.selection.issue();
    auto id=text(body,"photoId");
    auto kind=number(body,"kind");
    auto photo=store().photo(id);
    if (!photo || id!=active_ || (kind!=5 && kind!=6)) return;
    auto current=[this,ticket]{return !stopping_ && tasks_.selection.accepts(ticket);};
    decode_.push([this,info=*photo,kind,token=field(body,"token"),current] {
        if (!current()) return;
        Json result={{"photoId",info.id},{"token",token},{"kind",kind}};
        try {
#ifdef KOMA_WINDOWS_SELECTION
            Apartment com;
            auto mask=selectionMask(info,kind==6,current);
            if (!mask.empty()) result["raster"]=std::move(mask);
            else result["reason"]=kind==6?"未识别到明显天空，可用颜色范围手动选择。":"未识别到清晰主体，可用画笔手动选择。";
#else
            result["reason"]="此构建没有包含本地选择模型，可用画笔或颜色范围手动选择。";
#endif
        } catch (const std::exception& e) {result["reason"]=e.what();}
        post_([this,current,result=std::move(result)]{
            if (current() && active_==text(result,"photoId")) notify_("onSelection",result);
        });
    },&tasks_.selection);
}
} // namespace koma::windows
