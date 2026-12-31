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

// Connected is all but the picture.
typedef NS_ENUM(NSInteger, RPEvent) { RPEventConnected, RPEventPlaying, RPEventEnded, RPEventRetry };

// Most of these take seconds: call them off the main thread.
@interface RPRemote : NSObject
+ (void)speak:(NSString*)language;
+ (NSArray<RPConsole*>*)searchAt:(NSString*)address seconds:(double)seconds;
+ (void)wake:(NSString*)address key:(NSString*)key;
+ (nullable RPKeys*)registerAt:(NSString*)address account:(NSData*)account pin:(NSString*)pin error:(NSError**)error;
@end

@interface RPStop : NSObject
@property(readonly) BOOL stopped;
- (void)stop;  // from any thread
@end

// A socket on the way to a console that isn't at home. Places are "address:port".
// Names have 20 bytes. All but open take their time.
@interface RPPath : NSObject
+ (nullable RPPath*)open;
- (NSString*)home;
- (NSArray<NSString*>*)outside;  // the likeliest first
- (nullable NSString*)find:(NSArray<NSString*>*)places name:(NSData*)name number:(uint16_t)number
                      peer:(NSData*)peer peerNumber:(uint16_t)peerNumber until:(RPStop*)stop;
- (BOOL)settle:(NSString*)path name:(NSData*)name number:(uint16_t)number
          peer:(NSData*)peer peerNumber:(uint16_t)peerNumber seconds:(double)seconds until:(RPStop*)stop;
@end

// Opens paths to a console that's far away. Each may take long, and is called on a thread of its own.
@protocol RPPaths <NSObject>
- (nullable RPPath*)control;
- (nullable NSData*)secrets;  // the account, our two random blocks and the console's: 56 bytes
- (nullable RPPath*)stream;
- (void)stop;
@end

// How the line does.
@interface RPLine : NSObject
@property(readonly) NSInteger targetKbps;  // what the console allows itself by now
@property(readonly) int64_t bytes;
@property(readonly) NSInteger enoughKbps;  // when thrifty: the least that did, or 0
@property(readonly) NSInteger nextKbps;  // at high rates: what to begin with the next time, or 0
@property(readonly) BOOL stuck;  // when thrifty: it takes a new session to get enough again
@end

@interface RPPlayer : NSObject
// `thrifty` is where to begin looking for the least data that will do, or 0; `enough` is what was found the last time.
// The handler is called on a thread of the player's own.
- (nullable instancetype)initWithAddress:(NSString*)address registKey:(NSString*)registKey sessionKey:(NSString*)sessionKey
                                    kbps:(NSInteger)kbps thrifty:(NSInteger)thrifty enough:(NSInteger)enough
                                   paths:(nullable id<RPPaths>)paths layer:(AVSampleBufferDisplayLayer*)layer
                                 handler:(void (^)(RPEvent event, NSString* text))handler;
- (void)restAtTheEnd;  // stop will put the console into rest mode first
- (void)stop;  // waits for the console to be told
- (void)limit:(NSInteger)kbps;  // only downwards
- (RPLine*)line;
- (void)setButtons:(uint32_t)buttons l2:(float)l2 r2:(float)r2 leftX:(float)lx leftY:(float)ly rightX:(float)rx rightY:(float)ry;
// Where fingers are on the touchpad, from 0 to 1. Goes along with the next setButtons.
- (void)setFinger:(NSInteger)index down:(BOOL)down x:(float)x y:(float)y;
@end

NS_ASSUME_NONNULL_END
