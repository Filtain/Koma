#pragma once
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <errno.h>
#include <copyfile.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

// Both callers supply a single filename. Keep enough space for suffixes even
// on filesystems which count bytes, and never split a composed character.
static NSString* export_stem(NSString* name) {
    NSString* stem = name.stringByDeletingPathExtension;
    while ([stem lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > 230) {
        NSRange last=[stem rangeOfComposedCharacterSequenceAtIndex:stem.length-1];
        stem=[stem substringToIndex:last.location];
    }
    return stem.length ? stem : @"Koma";
}

static inline NSString* export_name(NSString* source, NSDictionary* edit, NSString* ext) {
    NSString* rid = [edit[@"filmDisabled"] boolValue] ? @"original" : edit[@"recipeId"];
    if (![rid isKindOfClass:NSString.class] || !rid.length || [rid containsString:@"/"] || [rid containsString:@":"]) rid=@"koma";
    NSString* stem = [source.lastPathComponent.stringByDeletingPathExtension stringByReplacingOccurrencesOfString:@":" withString:@"_"];
    return [NSString stringWithFormat:@"%@_%@.%@", stem, rid, ext];
}

// Capture the selected directory before rendering. Do not follow a new volume
// or a replacement directory that later occupies the same path.
struct ExportDestination {
    struct stat identity{};
    int error=0;
    // Actual encoded raster after projection, framing and output conversion.
    size_t width=0, height=0, bitsPerChannel=0;
    explicit ExportDestination(NSURL* dir) {
        if (stat(dir.fileSystemRepresentation,&identity)!=0) error=errno;
        else if (!S_ISDIR(identity.st_mode)) error=ENOTDIR;
    }
    bool matches(const struct stat& now) const {
        return !error && identity.st_dev==now.st_dev && identity.st_ino==now.st_ino &&
            identity.st_birthtimespec.tv_sec==now.st_birthtimespec.tv_sec &&
            identity.st_birthtimespec.tv_nsec==now.st_birthtimespec.tv_nsec;
    }
    bool available(NSURL* dir) {
        if (error) return false;
        struct stat now{};
        if (stat(dir.fileSystemRepresentation,&now)!=0) error=errno;
        else if (!matches(now)) error=ESTALE;
        return !error;
    }
    NSString* message() const {
        if (error==EFBIG) return @"输出尺寸过大，请减小尺寸后重试";
        if (error==ENOMEM) return @"可用内存不足，请释放内存后重试";
        if (error==ENOSPC || error==EDQUOT) return @"目标磁盘空间不足";
        if (error==EACCES || error==EPERM || error==EROFS) return @"目标文件夹不可写";
        if (error==ESTALE || error==ENOENT || error==ENXIO || error==ENOTDIR) return @"目标磁盘已断开或文件夹已更换";
        return error ? @"无法写入或同步目标文件" : @"原片变化、解码或渲染失败";
    }
};

// Use the same opened directory throughout publication, even if it is renamed.
static int copy_export_exclusive(int dir,const char* temp,const char* path,decltype(&fcopyfile) copyBytes=&fcopyfile) {
    int src=openat(dir,temp,O_RDONLY|O_NOFOLLOW);
    if (src<0) return errno;
    int out=openat(dir,path,O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW,0600);
    if (out<0) {
        int err=errno;
        close(src);
        return err;
    }
    struct stat own{}, current{};
    bool known=fstat(out,&own)==0;
    int err=0;
    if (copyBytes(src,out,nullptr,COPYFILE_DATA)!=0 || fsync(out)!=0) err=errno ?: EIO;
    close(src);
    if (close(out)!=0 && !err) err=errno;
    if (!err) unlinkat(dir,temp,0);
    else if (known && fstatat(dir,path,&current,AT_SYMLINK_NOFOLLOW)==0 &&
             own.st_dev==current.st_dev && own.st_ino==current.st_ino) unlinkat(dir,path,0);
    return err;
}

static inline NSURL* publish_export(int dir, NSString* temp, NSURL* requested, int& error) {
    NSURL* parent=requested.URLByDeletingLastPathComponent;
    NSString* stem=export_stem(requested.lastPathComponent);
    for (NSUInteger n=1;n<=10000;++n) {
        NSString* base = n==1 ? stem : [stem stringByAppendingFormat:@" (%lu)",(unsigned long)n];
        NSString* name=[base stringByAppendingPathExtension:requested.pathExtension];
        if (!name.length || ![name.lastPathComponent isEqual:name]) { error=EINVAL; return nil; }
        const char* src=temp.fileSystemRepresentation;
        const char* dst=name.fileSystemRepresentation;
        int err=renameatx_np(dir,src,dir,dst,RENAME_EXCL)==0 ? 0 : errno;
        if (err==ENOTSUP || err==EINVAL || err==EOPNOTSUPP)
            err=copy_export_exclusive(dir,src,dst);
        if (!err) return [parent URLByAppendingPathComponent:name isDirectory:NO];
        if (err!=EEXIST && err!=EISDIR && err!=ENOTEMPTY) { error=err; return nil; }
    }
    error=EEXIST;
    return nil;
}

struct ExportWriter {
    int fd, error=0;
    static size_t writeBytes(void* context,const void* data,size_t size) {
        auto& sink=*static_cast<ExportWriter*>(context);
        size_t written=0;
        while (!sink.error && written<size) {
            ssize_t n=write(sink.fd,static_cast<const char*>(data)+written,size-written);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) { sink.error=n<0 ? errno : EIO; break; }
            written+=size_t(n);
        }
        return written;
    }
};
