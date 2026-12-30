#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>
#include "koma_library.hpp"

namespace koma::windows {
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
using Path=fs::path;
using Bytes=std::vector<uint8_t>;
using Blob=std::shared_ptr<const Bytes>;

std::wstring wide(const std::string& value);
std::string utf8(const std::wstring& value);
void check(HRESULT result,const char* operation);
Path installPath();
Path dataPath();
std::string extension(const Path& path);
bool supported(const Path& path);
bool isRaw(const Path& path);
Bytes readFile(const Path& path,size_t limit=32*1024*1024);
void publish(const Path& path,const Bytes& data);
void replacePreference(const Path& path,const Bytes& data);
std::vector<Path> choosePhotos(HWND owner,bool single=false,bool folder=false);
Path chooseDestination(HWND owner,const Path& suggested,bool image=true);
Path chooseCatalog(HWND owner,bool external=false);
Path uniqueDestination(const Path& dir,const Path& name);

struct Apartment {
    Apartment() { check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM worker"); }
    ~Apartment() { CoUninitialize(); }
    Apartment(const Apartment&)=delete;
    Apartment& operator=(const Apartment&)=delete;
};

struct Image {
    unsigned width=0,height=0;
    std::vector<float> pixels; // scene-linear sRGB, RGBA, EXIF orientation already applied
    bool raw=false,jpeg=false;
};
catalog::Photo inspect(const Path& path);
Image decode(const Path& path,unsigned edge,int highlights=2);
Image decodeMemory(const Bytes& data,unsigned edge);
Blob thumbnail(const Path& path,unsigned edge=300);
Blob preview(const Image& image,float baseEv);
Blob jpeg(const float* srgb,unsigned w,unsigned h,float quality=.93f);
Bytes exportProfile(int space);
struct MissingIccEncoder : std::runtime_error { using std::runtime_error::runtime_error; };
Bytes encode(const uint8_t* rgba,unsigned w,unsigned h,const std::string& format,int bits,float quality=.95f,int space=0);
} // namespace koma::windows
