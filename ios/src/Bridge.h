// The C++ side, as Swift sees it.
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface RPConsole : NSObject
@property(readonly) NSString* name;
@property(readonly) NSString* address;
@property(readonly) NSString* identifier;
@property(readonly) BOOL awake;
@end

@interface RPKeys : NSObject
@property(readonly) NSString* registKey;
@property(readonly) NSString* sessionKey;
@end

typedef NS_ENUM(NSInteger, RPEvent) { RPEventPlaying, RPEventEnded, RPEventRetry };

// These take seconds: call them off the main thread.
@interface RPRemote : NSObject
+ (NSArray<RPConsole*>*)searchAt:(NSString*)address seconds:(double)seconds;
+ (void)wake:(NSString*)address key:(NSString*)key;
+ (nullable RPKeys*)registerAt:(NSString*)address account:(NSData*)account pin:(NSString*)pin error:(NSError**)error;
@end

@interface RPPlayer : NSObject
// The handler is called on a thread of the player's own.
- (nullable instancetype)initWithAddress:(NSString*)address registKey:(NSString*)registKey sessionKey:(NSString*)sessionKey
                                    kbps:(NSInteger)kbps layer:(AVSampleBufferDisplayLayer*)layer
                                 handler:(void (^)(RPEvent event, NSString* text))handler;
- (void)stop;  // waits for the console to be told
- (void)setButtons:(uint32_t)buttons l2:(float)l2 r2:(float)r2 leftX:(float)lx leftY:(float)ly rightX:(float)rx rightY:(float)ry;
// Where fingers are on the touchpad, from 0 to 1. Goes along with the next setButtons.
- (void)setFinger:(NSInteger)index down:(BOOL)down x:(float)x y:(float)y;
@end

NS_ASSUME_NONNULL_END
