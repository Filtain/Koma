#include "koma_catalog_files.hpp"
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <stdio.h>
#endif
#endif

namespace koma::catalog::files {
namespace fs=std::filesystem;
namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

// A second editor must never drain the first one's outstanding requests.
// A separate, empty file avoids interfering with SQLite's own locks. A crash
// releases the OS handle automatically. Never unlink the file while unlocking.
std::intptr_t claim(const fs::path& db) {
    auto path=fs::weakly_canonical(db);
    path+=".koma-owner";
    const char* reason="Catalog in use by another editor, or directory not writable";
#ifdef _WIN32
    HANDLE owner=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
                             FILE_ATTRIBUTE_HIDDEN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    require(owner!=INVALID_HANDLE_VALUE,reason);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(owner,&info) ||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nFileSizeHigh || info.nFileSizeLow || info.nNumberOfLinks!=1) {
        CloseHandle(owner);
        throw std::runtime_error("Invalid catalog owner file");
    }
    return reinterpret_cast<std::intptr_t>(owner);
#else
    int fd=::open(path.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
    require(fd>=0,reason);
    struct stat status{};
    if (::fstat(fd,&status) || !S_ISREG(status.st_mode) || status.st_nlink!=1 ||
        status.st_size || ::flock(fd,LOCK_EX|LOCK_NB)) {
        ::close(fd);
        throw std::runtime_error(reason);
    }
    return fd;
#endif
}
void release(std::intptr_t owner) noexcept {
    if (owner==-1) return;
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(owner));
#else
    ::close(int(owner));
#endif
}

bool localFile(const fs::path& file) {
    if (!file.is_absolute()) return false;
#ifdef _WIN32
    auto root=file.root_path().wstring();
    if (root.size()!=3 || root[1]!=L':') return false;
    const auto type=GetDriveTypeW(root.c_str());
    if (type!=DRIVE_FIXED && type!=DRIVE_REMOVABLE && type!=DRIVE_RAMDISK) return false;
#endif
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(file,ec));
}

void sync(const fs::path& path) {
#ifdef _WIN32
    HANDLE f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(f!=INVALID_HANDLE_VALUE,"Open for flush failed");
    bool ok=FlushFileBuffers(f)!=0;
    CloseHandle(f);
#else
    fs::permissions(path,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
    int f=::open(path.c_str(),O_RDWR);
    require(f>=0,"Open for flush failed");
    bool ok=::fsync(f)==0;
    ::close(f);
#endif
    require(ok,"File flush failed");
}

void publish(const fs::path& staged,const fs::path& path,bool replace) {
#ifdef _WIN32
    require(MoveFileExW(staged.c_str(),path.c_str(),
          MOVEFILE_WRITE_THROUGH | (replace?MOVEFILE_REPLACE_EXISTING:0))!=0,"Could not publish file");
#elif defined(__APPLE__)
    require(renamex_np(staged.c_str(),path.c_str(),replace?0:RENAME_EXCL)==0,"Could not publish file");
#else
    if (replace) fs::rename(staged,path);
    else fs::create_hard_link(staged,path);
#endif
#ifndef _WIN32
    const int dir=::open(path.parent_path().c_str(),O_RDONLY|O_DIRECTORY);
    if (dir>=0) { ::fsync(dir); ::close(dir); }
#endif
}
} // namespace koma::catalog::files
