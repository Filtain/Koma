#pragma once
#import "KomaAppPrivate.hpp"

// Only these explicit command families receive validated WebKit messages.
@interface ChromaFilmAppDelegate (WebLibrary)
- (BOOL)dispatchLibraryAction:(NSString*)action body:(NSDictionary*)body;
@end

@interface ChromaFilmAppDelegate (WebVariants)
- (BOOL)dispatchVariantsAction:(NSString*)action body:(NSDictionary*)body;
@end

@interface ChromaFilmAppDelegate (WebRender)
- (BOOL)dispatchRenderAction:(NSString*)action body:(NSDictionary*)body;
@end

@interface ChromaFilmAppDelegate (WebAnalysis)
- (BOOL)dispatchAnalysisAction:(NSString*)action body:(NSDictionary*)body;
@end

@interface ChromaFilmAppDelegate (WebOutput)
- (BOOL)dispatchOutputAction:(NSString*)action body:(NSDictionary*)body;
@end
