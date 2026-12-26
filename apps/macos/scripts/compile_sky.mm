#import <CoreML/CoreML.h>
#import <Foundation/Foundation.h>

int main(int argc,const char** argv) {
    @autoreleasepool {
        if (argc!=3) return 2;
        NSError* error=nil;
        NSURL* source=[NSURL fileURLWithPath:@(argv[1])];
        NSURL* compiled=[MLModel compileModelAtURL:source error:&error];
        if (!compiled || ![NSFileManager.defaultManager moveItemAtURL:compiled
            toURL:[NSURL fileURLWithPath:@(argv[2])] error:&error]) {
            NSLog(@"SkySegmentation compilation failed: %@",error);
            return 1;
        }
    }
}
