#include "WindowsIO.hpp"
#include "koma_catalog_store.hpp"
#include "koma_xmp.hpp"
#include "../../../core/raw/koma_raw_probe.hpp"
#include "koma_preview_color.hpp"
#include "koma_engine.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <propvarutil.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <limits>
#include <set>
#include <thread>

namespace koma::windows {
namespace {
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle() { reset(); }
    void reset() {
        if (value && value!=INVALID_HANDLE_VALUE) CloseHandle(value);
        value=nullptr;
    }
};

void winCheck(BOOL ok,const char* op) {
    if (!ok) throw std::runtime_error(std::string(op)+" (Win32 "+std::to_string(GetLastError())+")");
}

std::wstring lower(std::wstring value) {
    std::transform(value.begin(),value.end(),value.begin(),[](wchar_t c){return std::towlower(c);});
    return value;
}

const std::set<std::string> rawTypes{"dng","arw","nef","nrw","raf","rw2","cr2","cr3","crw",
    "orf","pef","srw","3fr","iiq","rwl","erf","mef","mos","srf","sr2","x3f","mrw","raw"};
const std::set<std::string> bitmapTypes{"jpg","jpeg","png","tif","tiff","bmp","heic","heif","webp"};
const COMDLG_FILTERSPEC photoTypes[]={
    {L"照片与数码底片",L"*.jpg;*.jpeg;*.png;*.tif;*.tiff;*.bmp;*.heic;*.heif;*.webp;*.dng;*.arw;*.nef;*.nrw;*.raf;*.rw2;*.cr2;*.cr3;*.crw;*.orf;*.pef;*.srw;*.3fr;*.iiq;*.rwl;*.erf;*.mef;*.mos;*.srf;*.sr2;*.x3f;*.mrw;*.raw"},
    {L"所有文件",L"*.*"}};
const COMDLG_FILTERSPEC catalogTypes[]={{L"Koma 图库",L"*.sqlite;*.sqlite3;*.db;*.komacatalog"}};
const COMDLG_FILTERSPEC externalTypes[]={{L"Lightroom Classic / Capture One",L"*.lrcat;*.cocatalogdb;*.cosessiondb"}};
const COMDLG_FILTERSPEC outputTypes[]={{L"JPEG · sRGB",L"*.jpg"},{L"PNG · sRGB",L"*.png"},{L"TIFF · 16 bit sRGB",L"*.tif"}};

Path itemPath(IShellItem* item) {
    PWSTR raw=nullptr;
    check(item->GetDisplayName(SIGDN_FILESYSPATH,&raw),"Read selected path");
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owner(raw,CoTaskMemFree);
    return Path(raw);
}

std::vector<Path> pick(HWND owner,bool single,bool folder,const COMDLG_FILTERSPEC* catalog) {
    ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)),"Open dialog");
    DWORD flags=0;
    check(dialog->GetOptions(&flags),"Open options");
    flags|=FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|FOS_PATHMUSTEXIST|FOS_FILEMUSTEXIST;
    if (!single) flags|=FOS_ALLOWMULTISELECT;
    if (folder) flags|=FOS_PICKFOLDERS;
    check(dialog->SetOptions(flags),"Set options");
    if (!folder) {
        check(dialog->SetFileTypes(catalog?1:ARRAYSIZE(photoTypes),catalog?catalog:photoTypes),"File types");
    }
    HRESULT hr=dialog->Show(owner);
    if (hr==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(hr,"Choose file");
    ComPtr<IShellItemArray> items;
    check(dialog->GetResults(&items),"Read selection");
    DWORD count=0;
    check(items->GetCount(&count),"Count selection");
    std::vector<Path> paths;
    for (DWORD i=0;i<count;++i) {
        ComPtr<IShellItem> item;
        check(items->GetItemAt(i,&item),"Selected item");
        paths.push_back(itemPath(item.Get()));
    }
    return paths;
}

void writeAtomic(const Path& path,const Bytes& data,bool appPreference) {
    if (path.empty() || data.empty() || !path.is_absolute() || path.filename().wstring().find(L':')!=std::wstring::npos)
        throw std::invalid_argument("Invalid output");
    auto temp=path.parent_path()/(L".koma-"+wide(catalog::Store::newId())+L".part");
    Handle file(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr));
    winCheck(file.value!=INVALID_HANDLE_VALUE,"Create temporary file");
    try {
        for (size_t offset=0;offset<data.size();) {
            DWORD wrote=0;
            auto count=DWORD(std::min<size_t>(data.size()-offset,1<<20));
            winCheck(WriteFile(file.value,data.data()+offset,count,&wrote,nullptr) && wrote,"Write output");
            offset+=wrote;
        }
        winCheck(FlushFileBuffers(file.value),"Flush output");
        file.reset();
        // Never replace an existing photo, even if another process created
        // the destination between the save dialog and the end of rendering.
        winCheck(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|
                             (appPreference?MOVEFILE_REPLACE_EXISTING:0)),"Publish file");
    } catch (...) {
        file.reset();
        DeleteFileW(temp.c_str()); // Only our own CREATE_NEW staging file.
        throw;
    }
}
} // namespace

std::wstring wide(const std::string& value) {
    if (value.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    if (n<=0) throw std::invalid_argument("Invalid UTF-8");
    std::wstring out(n,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n);
    return out;
}
std::string utf8(const std::wstring& value) {
    if (value.empty()) return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    if (n<=0) throw std::invalid_argument("Invalid UTF-16");
    std::string out(n,'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n,nullptr,nullptr);
    return out;
}
void check(HRESULT hr,const char* operation) {
    if (SUCCEEDED(hr)) return;
    char code[24]{};
    std::snprintf(code,sizeof(code)," (0x%08lX)",static_cast<unsigned long>(hr));
    throw std::runtime_error(std::string(operation)+code);
}
Path installPath() {
    std::wstring path(32768,L'\0');
    DWORD n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if (!n || n==path.size()) throw std::runtime_error("Missing app path");
    path.resize(n);
    return Path(path).parent_path();
}
Path dataPath() {
    PWSTR raw=nullptr;
    check(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_CREATE,nullptr,&raw),"Local app data");
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owner(raw,CoTaskMemFree);
    return Path(raw)/L"Koma";
}
std::string extension(const Path& path) {
    auto value=lower(path.extension().wstring());
    return value.empty()?std::string{}:utf8(value.substr(1));
}
bool supported(const Path& path) { auto ext=extension(path); return bitmapTypes.count(ext)||rawTypes.count(ext); }
bool isRaw(const Path& path) { return rawTypes.count(extension(path))!=0; }

Bytes readFile(const Path& path,size_t limit) {
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    if (!stream) throw std::runtime_error("Cannot open file");
    auto len=stream.tellg();
    if (len<0 || uint64_t(len)>limit) throw std::runtime_error("Invalid file size");
    Bytes data(static_cast<size_t>(len));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(data.data()),len)) throw std::runtime_error("Incomplete file");
    return data;
}
void publish(const Path& path,const Bytes& data) { writeAtomic(path,data,false); }
void replacePreference(const Path& path,const Bytes& data) { writeAtomic(path,data,true); }
std::vector<Path> choosePhotos(HWND owner,bool single,bool folder) { return pick(owner,single,folder,nullptr); }
Path chooseCatalog(HWND owner,bool external) {
    auto result=pick(owner,true,false,external?externalTypes:catalogTypes);
    return result.empty()?Path{}:result[0];
}
Path chooseDestination(HWND owner,const Path& suggested,bool image) {
    ComPtr<IFileSaveDialog> dialog;
    check(CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)),"Save dialog");
    DWORD flags=0;
    dialog->GetOptions(&flags);
    check(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|FOS_PATHMUSTEXIST|FOS_NOTESTFILECREATE),"Save options");
    auto ext=suggested.extension().wstring();
    auto wildcard=L"*"+ext;
    COMDLG_FILTERSPEC custom{L"Koma",wildcard.c_str()};
    check(dialog->SetFileTypes(image?ARRAYSIZE(outputTypes):1,image?outputTypes:&custom),"Save types");
    check(dialog->SetFileName(suggested.stem().c_str()),"Suggested name");
    dialog->SetDefaultExtension(image?L"jpg":ext.c_str()+1);
    HRESULT hr=dialog->Show(owner);
    if (hr==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(hr,"Choose destination");
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item),"Save location");
    auto path=itemPath(item.Get());
    if (fs::exists(path)) throw std::runtime_error("文件已存在，请选择新文件名。原文件已保留。");
    return path;
}
Path uniqueDestination(const Path& dir,const Path& name) {
    for (int n=0;n<100000;++n) {
        auto file=n?Path(name.stem().wstring()+L" ("+std::to_wstring(n)+L")"+name.extension().wstring()):name;
        auto path=dir/file.filename();
        if (!fs::exists(path)) return path;
    }
    throw std::runtime_error("无可用的文件名");
}

namespace {
void dimensions(unsigned w,unsigned h) {
    if (!w || !h || w>200000 || h>200000 || uint64_t(w)*h>150000000)
        throw std::runtime_error("照片尺寸超出支持范围");
}

Image rawFrame(const Path& path,unsigned edge,int highlights,raw::Probe* probe=nullptr) {
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle reader,writer;
    winCheck(CreatePipe(&reader.value,&writer.value,&sa,1<<20),"RAW pipe");
    winCheck(SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0),"Secure RAW pipe");
    Handle nullFile(CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                &sa,OPEN_EXISTING,0,nullptr));
    winCheck(nullFile.value!=INVALID_HANDLE_VALUE,"RAW console");
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb=sizeof(startup);
    startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput=writer.value;
    startup.StartupInfo.hStdInput=startup.StartupInfo.hStdError=nullFile.value;
    SIZE_T length=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&length);
    std::vector<unsigned char> storage(length);
    startup.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    winCheck(InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&length),"RAW handle list");
    std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST,decltype(&DeleteProcThreadAttributeList)>
        attributes(startup.lpAttributeList,DeleteProcThreadAttributeList);
    HANDLE inherited[]={writer.value,nullFile.value};
    winCheck(UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       inherited,sizeof(inherited),nullptr,nullptr),"Limit RAW handles");
    const auto exe=installPath()/L"koma-raw.exe";
    if (path.wstring().find(L'"')!=std::wstring::npos) throw std::invalid_argument("Invalid RAW path");
    auto command=L"\""+exe.wstring()+L"\" \""+path.wstring()+L"\" "+(probe?L"--probe":std::to_wstring(edge)+L" "+std::to_wstring(highlights));
    PROCESS_INFORMATION info{};
    winCheck(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,
                            CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,exe.parent_path().c_str(),
                            &startup.StartupInfo,&info),"Start RAW decoder");
    Handle process(info.hProcess),primary(info.hThread);
    writer.reset();
    // Bound a stuck native decoder without inheriting unrelated catalog/file handles.
    std::thread deadline([&]{
        if (WaitForSingleObject(process.value,180000)==WAIT_TIMEOUT) TerminateProcess(process.value,ERROR_TIMEOUT);
    });
    auto receive=[&](void* data,size_t count) {
        auto dest=static_cast<uint8_t*>(data);
        while (count) {
            DWORD n=0;
            if (!ReadFile(reader.value,dest,DWORD(std::min<size_t>(count,1<<20)),&n,nullptr) || !n)
                throw std::runtime_error("RAW 解码失败或数据不完整");
            dest+=n;
            count-=n;
        }
    };
    Image output;
    try {
        if (probe) {
            receive(probe,sizeof(*probe));
            if (probe->magic!=raw::Probe{}.magic) throw std::runtime_error("Invalid RAW metadata");
            dimensions(probe->width,probe->height);
        } else {
            uint32_t header[3]{};
            receive(header,sizeof(header));
            if (header[0]!=0x35574152) throw std::runtime_error("Invalid RAW5 protocol");
            dimensions(header[1],header[2]);
            if (edge && std::max(header[1],header[2])>edge) throw std::runtime_error("Invalid RAW5 extent");
            output.width=header[1]; output.height=header[2]; output.raw=true;
            output.pixels.resize(size_t(header[1])*header[2]*4);
            receive(output.pixels.data(),output.pixels.size()*sizeof(float));
        }
    } catch (...) {
        reader.reset();
        if (WaitForSingleObject(process.value,0)==WAIT_TIMEOUT) TerminateProcess(process.value,ERROR_INVALID_DATA);
        deadline.join();
        throw;
    }
    reader.reset();
    deadline.join();
    DWORD code=0;
    if (!GetExitCodeProcess(process.value,&code) || code) throw std::runtime_error("RAW 显影进程异常退出");
    return output;
}

ComPtr<IWICImagingFactory> factory() {
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),"WIC");
    return wic;
}

struct Frame {
    ComPtr<IWICImagingFactory> wic=factory();
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICMetadataQueryReader> metadata;
    unsigned w=0,h=0;
    int orientation=1;
    bool jpeg=false;
    explicit Frame(const Path& path) {
        check(wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder),
              "无法读取照片，请检查格式和系统解码器");
        readHeader();
    }
    explicit Frame(const Bytes& file) {
        if (file.empty() || file.size()>24*1024*1024) throw std::runtime_error("参考图文件过大");
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(file.data(),UINT(file.size())));
        if (!stream) throw std::bad_alloc();
        check(wic->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder),
              "无法识别此参考图格式");
        readHeader();
    }
    void readHeader() {
        check(decoder->GetFrame(0,&frame),"读取照片");
        check(frame->GetSize(&w,&h),"读取尺寸");
        dimensions(w,h);
        GUID format{};
        decoder->GetContainerFormat(&format);
        jpeg=format==GUID_ContainerFormatJpeg;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata))) {
            orientation=int(number(274));
            if (orientation<1 || orientation>8) orientation=1;
        }
    }
    bool query(unsigned tag,PROPVARIANT& value,bool exif=false) const {
        if (!metadata) return false;
        std::wstring key=jpeg?L"/app1/ifd":L"/ifd";
        if (exif) key+=L"/exif";
        key+=L"/{ushort="+std::to_wstring(tag)+L"}";
        return SUCCEEDED(metadata->GetMetadataByName(key.c_str(),&value));
    }
    double number(unsigned tag,bool exif=false) const {
        PROPVARIANT p{};
        if (!query(tag,p,exif)) return 0;
        double value=0;
        if (p.vt==VT_UI2) value=p.uiVal;
        else if (p.vt==VT_UI4) value=p.ulVal;
        else if (p.vt==VT_UI8 && p.uhVal.HighPart) value=double(p.uhVal.LowPart)/p.uhVal.HighPart;
        PropVariantClear(&p);
        return value;
    }
    std::string text(unsigned tag,bool exif=false) const {
        PROPVARIANT p{};
        if (!query(tag,p,exif)) return {};
        std::string value;
        if (p.vt==VT_LPWSTR && p.pwszVal) value=utf8(p.pwszVal);
        if (p.vt==VT_LPSTR && p.pszVal) {
            value=p.pszVal;
            if (!value.empty() && !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0))
                value.clear();
        }
        PropVariantClear(&p);
        if (value.size()>1024) return {};
        while (!value.empty() && value.back()==' ') value.pop_back();
        return value;
    }

    Image decode(unsigned edge) const {
        ComPtr<IWICBitmapSource> source=frame;
        unsigned sw=w,sh=h;
        if (edge && std::max(w,h)>edge) {
            double scale=double(edge)/std::max(w,h);
            sw=std::max(1u,unsigned(std::lround(w*scale)));
            sh=std::max(1u,unsigned(std::lround(h*scale)));
            ComPtr<IWICBitmapScaler> scaler;
            check(wic->CreateBitmapScaler(&scaler),"WIC scaler");
            check(scaler->Initialize(source.Get(),sw,sh,WICBitmapInterpolationModeFant),"缩放照片");
            source=scaler;
        }
        if (orientation!=1) {
            // EXIF 5 is transpose, 7 is transverse. WIC rotates before mirroring.
            static constexpr int flags[]={0,0,8,2,16,1|8,1,1|16,3};
            ComPtr<IWICBitmapFlipRotator> rotate;
            check(wic->CreateBitmapFlipRotator(&rotate),"WIC orientation");
            check(rotate->Initialize(source.Get(),WICBitmapTransformOptions(flags[orientation])),"EXIF orientation");
            source=rotate;
            check(source->GetSize(&sw,&sh),"Oriented dimensions");
        }
        IccMatrixTrcProfile icc;
        Mat3 toLinear=Mat3::identity();
        UINT count=0;
        if (SUCCEEDED(frame->GetColorContexts(0,nullptr,&count)) && count>0 && count<=16) {
            ComPtr<IWICColorContext> profile;
            check(wic->CreateColorContext(&profile),"ICC context");
            auto p=profile.Get();
            if (SUCCEEDED(frame->GetColorContexts(1,&p,&count)) && count) {
                UINT length=0;
                WICColorContextType type{};
                profile->GetType(&type);
                if (type==WICColorContextProfile && SUCCEEDED(profile->GetProfileBytes(0,nullptr,&length)) && length) {
                    if (length>16*1024*1024) throw std::runtime_error("ICC profile too large");
                    Bytes data(length);
                    check(profile->GetProfileBytes(length,data.data(),&length),"ICC profile");
                    if (parse_icc_matrix_trc(data.data(),length,icc) && icc.valid && !icc.isLutBased) {
                        toLinear=xyz_d65_to_rgb(ColorSpace::SRGB)*bradford_icc_d50_to_d65()*icc.rgbToXyzD50;
                    } else {
                        icc={};
                        ComPtr<IWICColorContext> target;
                        ComPtr<IWICColorTransform> transform;
                        check(wic->CreateColorContext(&target),"sRGB context");
                        check(target->InitializeFromExifColorSpace(1),"sRGB profile");
                        check(wic->CreateColorTransformer(&transform),"WIC transform");
                        check(transform->Initialize(source.Get(),profile.Get(),target.Get(),GUID_WICPixelFormat64bppRGBA),
                              "不支持此照片的 ICC 配置");
                        source=transform;
                    }
                }
            }
        }
        ComPtr<IWICBitmapSource> rgba;
        auto conversion=WICConvertBitmapSource(GUID_WICPixelFormat64bppRGBA,source.Get(),&rgba);
        const bool byteSource=FAILED(conversion);
        if(byteSource) {
            // Some WIC implementations lack the 8 -> 16 converter. Only
            // allow the equivalent byte path for already 8-bit inputs.
            GUID pixel{};
            check(source->GetPixelFormat(&pixel),"读取输入位深");
            if(pixel!=GUID_WICPixelFormat24bppBGR && pixel!=GUID_WICPixelFormat24bppRGB &&
               pixel!=GUID_WICPixelFormat32bppBGRA && pixel!=GUID_WICPixelFormat32bppRGBA &&
               pixel!=GUID_WICPixelFormat8bppGray) check(conversion,"转换到 16 位 RGB");
            check(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA,source.Get(),&rgba),"转换到 8 位 RGB");
        }
        dimensions(sw,sh);
        Image result;
        result.width=sw; result.height=sh; result.jpeg=jpeg;
        result.pixels.resize(size_t(sw)*sh*4);
        constexpr unsigned rows=32;
        std::vector<uint16_t> buffer(size_t(sw)*4*std::min(rows,sh));
        for (unsigned y=0;y<sh;y+=rows) {
            unsigned n=std::min(sh-y,rows);
            WICRect area{0,INT(y),INT(sw),INT(n)};
            unsigned stride=sw*(byteSource?4:8);
            auto bytes=reinterpret_cast<BYTE*>(buffer.data());
            check(rgba->CopyPixels(&area,stride,stride*n,bytes),"读取像素");
            auto dest=result.pixels.data()+size_t(y)*sw*4;
            for (size_t i=0;i<size_t(n)*sw*4;i+=4) {
                const auto p=buffer.data()+i;
                Vec3 v=byteSource?Vec3{bytes[i+2]/255.f,bytes[i+1]/255.f,bytes[i]/255.f}:
                                  Vec3{p[0]/65535.f,p[1]/65535.f,p[2]/65535.f};
                if (icc.valid) v=toLinear*Vec3{icc.rTrc.eval_eotf(v.x),icc.gTrc.eval_eotf(v.y),icc.bTrc.eval_eotf(v.z)};
                else v=eotf(ColorSpace::SRGB,v);
                dest[i]=v.x; dest[i+1]=v.y; dest[i+2]=v.z; dest[i+3]=1;
            }
        }
        return result;
    }
};
} // namespace

catalog::Photo inspect(const Path& path) {
    if (!path.is_absolute() || !supported(path) || !fs::is_regular_file(path)) throw std::invalid_argument("无效的照片路径");
    catalog::Photo photo;
    photo.id=catalog::Store::newId();
    photo.path=path.u8string(); photo.filename=path.filename().u8string();
    photo.folder=path.parent_path().u8string(); photo.ext=extension(path);
    photo.raw=isRaw(path);
    if (photo.raw) {
        // Identify in a helper process, even on systems without a WIC RAW codec.
        raw::Probe info;
        rawFrame(path,0,2,&info);
        auto attr=[](auto& data) {
            data[sizeof(data)-1]=0;
            return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data,-1,nullptr,0)?std::string(data):std::string();
        };
        photo.width=int(info.width); photo.height=int(info.height);
        photo.camera=attr(info.camera); photo.lens=attr(info.lens); photo.capturedAt=attr(info.capture);
        if (info.iso>0 && info.iso<10000000) photo.iso=int(info.iso);
        if (info.focal>0 && info.focal<100000) photo.focalMm=info.focal;
        if (info.aperture>0 && info.aperture<10000) photo.aperture=info.aperture;
        if (info.shutter>=1.e-8f && info.shutter<1000000)
            photo.shutter=info.shutter<1?"1/"+std::to_string(std::lround(1/info.shutter)):std::to_string(info.shutter);
    } else {
        Frame f(path);
        photo.width=int(f.orientation>=5?f.h:f.w); photo.height=int(f.orientation>=5?f.w:f.h);
        photo.camera=f.text(272); photo.lens=f.text(42036,true);
        photo.capturedAt=f.text(36867,true);
        if (photo.capturedAt.empty()) photo.capturedAt=f.text(306);
        photo.iso=int(f.number(34855,true));
        photo.focalMm=f.number(37386,true); photo.aperture=f.number(33437,true);
        auto exposure=f.number(33434,true);
        if (exposure>=1.e-8 && exposure<1000000) photo.shutter=exposure<1?"1/"+std::to_string(std::lround(1/exposure)):std::to_string(exposure);
    }
    catalog::xmp::Data data;
    if (catalog::xmp::read(photo.path,data)) {
        if (data.rating>=0) photo.rating=data.rating;
        if (data.colorTag>=0) photo.colorTag=data.colorTag;
        photo.favorite=data.favorite>0;
    }
    return photo;
}
Image decodeMemory(const Bytes& data,unsigned edge) {
    return Frame(data).decode(edge);
}
Image decode(const Path& path,unsigned edge,int highlights) {
    if (!supported(path)) throw std::runtime_error("不支持的照片格式");
    if (isRaw(path)) return rawFrame(path,edge,highlights);
    return Frame(path).decode(edge);
}

Bytes exportProfile(int space) {
    auto transfer=color_spec::kSRGBIccPara3;
    const char* names[]={"sRGB","Display P3","Adobe RGB","ProPhoto RGB","Rec.2020"};
    if (space<0 || space>4) throw std::invalid_argument("Invalid export profile");
    if (space==2) transfer={563.f/256,1,0,1,0};
    if (space==3) transfer={1.8f,1,0,1.f/16,1.f/32};
    if (space==4) transfer={1.f/.45f,1.f/1.09929683f,.09929683f/1.09929683f,1.f/4.5f,.08124286f};
    return build_synthetic_icc_v4_para3(bradford_d65_to_icc_d50()*rgb_to_xyz_d65(ColorSpace(space)),
                                             transfer,names[space]);
}

Bytes encode(const uint8_t* rgba,unsigned w,unsigned h,const std::string& format,int bits,float quality,int space) {
    dimensions(w,h);
    const bool jpg=format=="jpeg" || format=="jpg";
    const bool tif=format=="tiff" || format=="tif";
    if (!rgba || (!jpg && !tif && format!="png") || (bits!=8 && bits!=16) || (jpg && bits!=8))
        throw std::invalid_argument("不支持的导出格式");
    auto wic=factory();
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream),"Image stream");
    ComPtr<IWICBitmapEncoder> encoder;
    auto container=jpg?GUID_ContainerFormatJpeg:(tif?GUID_ContainerFormatTiff:GUID_ContainerFormatPng);
    check(wic->CreateEncoder(container,nullptr,&encoder),"创建编码器");
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"初始化编码器");
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    check(encoder->CreateNewFrame(&frame,&options),"创建输出帧");
    if (jpg && options) {
        PROPBAG2 prop{};
        prop.pstrName=const_cast<wchar_t*>(L"ImageQuality");
        VARIANT v{};
        v.vt=VT_R4; v.fltVal=std::clamp(quality,0.f,1.f);
        check(options->Write(1,&prop,&v),"JPEG quality");
    }
    check(frame->Initialize(options.Get()),"Start output frame");
    check(frame->SetSize(w,h),"Output size");
    auto requested=jpg?GUID_WICPixelFormat24bppBGR:(bits==16?GUID_WICPixelFormat64bppRGBA:GUID_WICPixelFormat32bppBGRA);
    auto actual=requested;
    check(frame->SetPixelFormat(&actual),"Output pixel format");
    if (actual!=requested) throw std::runtime_error("编码器不支持请求的位深");
    auto profile=exportProfile(space);
    ComPtr<IWICColorContext> context;
    check(wic->CreateColorContext(&context),"ICC context");
    check(context->InitializeFromMemory(profile.data(),UINT(profile.size())),"ICC data");
    auto rawContext=context.Get();
    auto iccStatus=frame->SetColorContexts(1,&rawContext);
    if(iccStatus==E_NOTIMPL || iccStatus==WINCODEC_ERR_UNSUPPORTEDOPERATION)
        throw MissingIccEncoder("编码器无法嵌入 ICC");
    check(iccStatus,"写入 ICC");
    // WIC's JPEG/PNG codecs take interleaved BGR(A). Avoid a second full
    // resolution copy, including when exporting 16-bit files.
    if (bits==8) {
        const unsigned nc=jpg?3:4;
        std::vector<BYTE> row(size_t(w)*nc,255);
        for (unsigned y=0;y<h;++y) {
            auto p=rgba+size_t(y)*w*4;
            for (unsigned x=0;x<w;++x) {
                row[x*nc]=p[x*4+2]; row[x*nc+1]=p[x*4+1]; row[x*nc+2]=p[x*4];
            }
            check(frame->WritePixels(1,w*nc,w*nc,row.data()),"Encoded pixels");
        }
    } else {
        UINT stride=w*unsigned(bits/2);
        check(frame->WritePixels(h,stride,stride*h,const_cast<BYTE*>(rgba)),"Output pixels");
    }
    check(frame->Commit(),"Finish frame");
    check(encoder->Commit(),"Finish file");
    STATSTG info{};
    check(stream->Stat(&info,STATFLAG_NONAME),"Encoded image length");
    if (!info.cbSize.QuadPart || info.cbSize.QuadPart>2147483647) throw std::runtime_error("输出文件过大");
    Bytes encoded(size_t(info.cbSize.QuadPart));
    check(stream->Seek({},STREAM_SEEK_SET,nullptr),"Reset image stream");
    ULONG read=0;
    check(stream->Read(encoded.data(),ULONG(encoded.size()),&read),"Encoded bytes");
    if (read!=encoded.size()) throw std::runtime_error("输出数据不完整");
    return encoded;
}
Blob jpeg(const float* srgb,unsigned w,unsigned h,float quality) {
    dimensions(w,h);
    Bytes rgba(size_t(w)*h*4);
    for (size_t i=0;i<rgba.size();++i) rgba[i]=uint8_t(unit_sample(srgb[i])*255+.5f);
    return std::make_shared<const Bytes>(encode(rgba.data(),w,h,"jpg",8,quality));
}
Blob preview(const Image& image,float baseEv) {
    OriginalPreview original(image.raw,baseEv,CF_RENDER_VERSION);
    Bytes rgba(image.pixels.size(),255);
    for (size_t i=0;i<rgba.size();i+=4) for (unsigned c=0;c<3;++c)
        rgba[i+c]=uint8_t(unit_sample(oetf_channel(ColorSpace::SRGB,original.srgb_linear(image.pixels[i+c])))*255+.5f);
    return std::make_shared<const Bytes>(encode(rgba.data(),image.width,image.height,"jpg",8,.92f));
}
Blob thumbnail(const Path& path,unsigned edge) {
    auto image=decode(path,edge);
    return preview(image,cf_compute_scene_metering_ev(image.pixels.data(),image.width,image.height,image.raw));
}
} // namespace koma::windows
