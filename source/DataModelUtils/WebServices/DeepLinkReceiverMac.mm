#if defined( __APPLE__ ) && !defined( VIEWER_ONLY )

#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h> // kInternetEventClass, kAEGetURL, keyDirectObject
#import <Foundation/Foundation.h>

// ProcessDeepLinkMac.cpp
extern "C" void siDeepLinkReceived( const char* url );

// Takes the links macOS sends this application as the Apple Event kAEGetURL. One handler serves an event, the last
// registered, so ours goes in after AppKit's
@interface SIDeepLinkReceiver : NSObject
@end

@implementation SIDeepLinkReceiver

- (void)handleGetURLEvent:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply
{
    @autoreleasepool
    {
        NSString* url = [[event paramDescriptorForKeyword:keyDirectObject] stringValue];
        if ( url.length )
            siDeepLinkReceived( url.UTF8String );
    }
}

@end

namespace
{

void sRegister( SIDeepLinkReceiver* receiver )
{
    [[NSAppleEventManager sharedAppleEventManager] setEventHandler:receiver
                                                       andSelector:@selector( handleGetURLEvent:withReplyEvent: )
                                                     forEventClass:kInternetEventClass
                                                        andEventID:kAEGetURL];
}

} // namespace

extern "C" void siInstallDeepLinkReceiver()
{
    // called from main, before the run loop has a pool of its own
    @autoreleasepool
    {
        // kept for the life of the process: the event manager does not retain its handler
        static SIDeepLinkReceiver* receiver = [[SIDeepLinkReceiver alloc] init];
        sRegister( receiver );
        // AppKit sets its own handler while the application finishes launching; the link that launched it comes after
        // that, so ours goes in again where Apple asks for it - at the will-finish-launching notification
        [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationWillFinishLaunchingNotification
                                                          object:nil
                                                           queue:nil
                                                      usingBlock:^( NSNotification* note ) {
                                                        (void)note;
                                                        sRegister( receiver );
                                                      }];
    }
}

#endif
