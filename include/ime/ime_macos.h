#ifndef IME_MACOS_H
#define IME_MACOS_H

#include <ime/ime.h>

#ifdef __OBJC__
#import <AppKit/AppKit.h>

IME_EXPORT
@interface IMEBridgeInputClient : NSObject <NSTextInputClient>

/* Return this property from the existing host view's -inputContext method. */
@property(nonatomic, readonly) NSTextInputContext *textInputContext;
/* Called for keyboard or mouse input. Pass an unhandled event to the host's normal path. */
- (BOOL)handleEvent:(NSEvent *)event;

- (instancetype)init NS_UNAVAILABLE;
+ (instancetype)new NS_UNAVAILABLE;

@end

#ifdef __cplusplus
extern "C" {
#endif

/* The host owns the root view. All views bound to the surface descend from it. */
IME_EXPORT ime_result ime_macos_attach(ime_runtime *runtime, NSView *root, ime_surface **out);

/* The context owns its responder bridge until destruction. Pass a view already under root.
   The view must call ime_context_focus/blur as its host and window focus change. */
IME_EXPORT ime_result ime_macos_bind(ime_context *context, NSView *view, IMEBridgeInputClient **out);

#ifdef __cplusplus
}
#endif
#endif /* __OBJC__ */

#endif
