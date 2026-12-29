#pragma once
#import "KomaAppPrivate.hpp"

NSDictionary* agentProfileForId(NSDictionary* profiles, NSString* rid);

@interface ChromaFilmAppDelegate (AgentProfiles)
- (NSDictionary*)agentProfiles;
@end

@interface ChromaFilmAppDelegate (AgentPreview)
- (NSDictionary*)agentPreview:(NSString*)path params:(NSDictionary*)params lastBase:(NSDictionary* __strong*)lastBase
                     samples:(NSArray*)samples
                      target:(NSURL*)target
                 destination:(ExportDestination*)dest jpeg:(NSData* __autoreleasing*)jpeg
                    outStats:(KomaReferenceMatch::ImageStats*)outStats
                  visualOpts:(NSDictionary*)visualOpts;
@end
