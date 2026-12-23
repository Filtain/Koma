#pragma once
#import "KomaAgentProtocol.hpp"
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>

// One Unix socket per app copy in the account's private macOS temporary
// directory. No shared clipboard, polling of the catalog, or TCP listener.
namespace KomaEditor {
using namespace KomaAgent;
static NSString* socketPath() {
    char dir[PATH_MAX];
    size_t n=confstr(_CS_DARWIN_USER_TEMP_DIR,dir,sizeof(dir));
    if (!n || n>sizeof(dir)) return nil;
    // macOS can spell the same executable /var/... or /private/var/...
    // depending on how the editor and CLI were launched. Keep distinct app
    // copies separate, but let both names for one copy reach its own window.
    const char* executable=NSBundle.mainBundle.executablePath.fileSystemRepresentation;
    char physical[PATH_MAX];
    if (!executable || !realpath(executable,physical)) return nil;
    uint64_t hash=14695981039346656037ULL;
    for (const char* p=physical;*p;p++)
        hash=(hash^uint8_t(*p))*1099511628211ULL;
    return [@(dir) stringByAppendingPathComponent:[NSString stringWithFormat:@"koma-%llx.sock",hash]];
}

static bool address(sockaddr_un& addr) {
    NSString* path=socketPath();
    addr.sun_family=AF_UNIX;
    addr.sun_len=sizeof(addr);
    return path && strlcpy(addr.sun_path,path.fileSystemRepresentation,sizeof(addr.sun_path))<sizeof(addr.sun_path);
}

static bool configure(int fd, int timeout) {
    uid_t uid;
    gid_t gid;
    timeval t{timeout,0};
    int yes=1;
    return !getpeereid(fd,&uid,&gid) && uid==geteuid() &&
        !setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes)) &&
        !setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t)) &&
        !setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
}

static bool sendObject(int fd, NSDictionary* value) {
    NSData* data=[NSJSONSerialization dataWithJSONObject:value options:NSJSONWritingWithoutEscapingSlashes error:nil];
    if (!data) return false;
    for (size_t offset=0;offset<data.length;) {
        ssize_t n=write(fd,(const char*)data.bytes+offset,data.length-offset);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        offset+=n;
    }
    return shutdown(fd,SHUT_WR)==0;
}

static NSDictionary* receive(int fd, size_t limit) {
    NSMutableData* buffer=[NSMutableData data];
    char chunk[16384];
    for (;;) {
        ssize_t n=read(fd,chunk,sizeof(chunk));
        if (n<0 && errno==EINTR) continue;
        if (n<0 || buffer.length+n>limit) return nil;
        if (!n) break;
        [buffer appendBytes:chunk length:n];
    }
    id value=[NSJSONSerialization JSONObjectWithData:buffer options:0 error:nil];
    return [value isKindOfClass:NSDictionary.class] ? value : nil;
}

static NSDictionary* request(NSString* name, NSDictionary* arguments) {
    sockaddr_un addr{};
    int fd=socket(AF_UNIX,SOCK_STREAM,0);
    if (fd<0 || !address(addr) || connect(fd,(sockaddr*)&addr,sizeof(addr)) || !configure(fd,90)) {
        if (fd>=0) close(fd);
        return failure(@"editor_offline",@"Open this Koma app and enable 文件 → 允许 Agent 控制编辑窗口.");
    }
    // Private render snapshots may contain several compressed mask planes.
    NSDictionary* reply=sendObject(fd,@{@"name":name,@"arguments":arguments}) ? receive(fd,96*1024*1024) : nil;
    close(fd);
    return reply ?: failure(@"editor_disconnected",@"Read editor state before retrying. The last action may have completed.");
}

using Reply=void (^)(NSDictionary*);
using Handler=void (^)(NSDictionary*,Reply);

static dispatch_source_t listenForEditor(Handler handler) {
    sockaddr_un addr{};
    if (!address(addr)) return nil;
    NSString* lockPath=[socketPath() stringByAppendingString:@".lock"];
    int lock=open(lockPath.fileSystemRepresentation,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock<0) return nil;
    if (flock(lock,LOCK_EX|LOCK_NB)) { close(lock); return nil; }
    struct stat old{};
    if (!lstat(addr.sun_path,&old) && S_ISSOCK(old.st_mode) && old.st_uid==geteuid()) unlink(addr.sun_path);
    int fd=socket(AF_UNIX,SOCK_STREAM,0);
    if (fd<0 || fcntl(fd,F_SETFD,FD_CLOEXEC) || fcntl(fd,F_SETFL,O_NONBLOCK) ||
        bind(fd,(sockaddr*)&addr,sizeof(addr)) || chmod(addr.sun_path,0600) || listen(fd,8)) {
        if (fd>=0) close(fd);
        close(lock);
        return nil;
    }
    auto queue=dispatch_queue_create("dev.koma.editor.ipc",DISPATCH_QUEUE_SERIAL);
    auto source=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,fd,0,queue);
    dispatch_source_set_event_handler(source,^{ @autoreleasepool {
        int client=accept(fd,nullptr,nullptr);
        if (client<0) return;
        fcntl(client,F_SETFD,FD_CLOEXEC);
        fcntl(client,F_SETFL,0);
        NSDictionary* call=configure(client,5) ? receive(client,1024*1024) : nil;
        if (call) {
            auto done=dispatch_semaphore_create(0);
            __block NSDictionary* result=nil;
            handler(call,^(NSDictionary* response){ result=response; dispatch_semaphore_signal(done); });
            if (!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,80*NSEC_PER_SEC)))
                sendObject(client,result);
        }
        close(client);
    }});
    dispatch_source_set_cancel_handler(source,^{
        close(fd);
        unlink(addr.sun_path);
        close(lock);
    });
    dispatch_resume(source);
    return source;
}
} // namespace KomaEditor
