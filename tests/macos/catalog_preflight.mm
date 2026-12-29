// Exercise the actual catalog restore path. Only work on a temporary copy.
#import "KomaCatalog.hpp"
#include <iostream>
#include <stdexcept>

void preflightAppleCatalog(const std::string& path, const std::string& stage) {
    @autoreleasepool {
        NSString* original=[NSString stringWithUTF8String:path.c_str()];
        NSString* folder=[NSString stringWithUTF8String:stage.c_str()];
        NSDictionary* result=snapshot_catalog(original,folder);
        if (!result || [result[@"photos"] unsignedIntegerValue]==0)
            throw std::runtime_error("macOS rejected the catalog during restore");
        std::cout<<"PASS macOS catalog restore, photos="<<[result[@"photos"] unsignedIntegerValue]
                 <<", edited="<<[result[@"edited"] unsignedIntegerValue]
                 <<", albums="<<[result[@"albums"] unsignedIntegerValue]<<'\n';
    }
}
