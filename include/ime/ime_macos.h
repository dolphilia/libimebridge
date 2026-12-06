#ifndef IME_MACOS_H
#define IME_MACOS_H

#include <ime/ime.h>

#ifdef __OBJC__
#include <libcocoa/appkit/text_input_client.h>
IME_EXPORT
@interface IMEBridgeInputClient : LibcocoaTextInputClient
@end
typedef NSView *ime_macos_view_ref;
typedef IMEBridgeInputClient *ime_macos_input_ref;
#else
typedef void *ime_macos_view_ref;
typedef void *ime_macos_input_ref;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The host owns the root view. All views bound to the surface descend from it. */
IME_EXPORT ime_result ime_macos_attach(ime_runtime *runtime, ime_macos_view_ref root, ime_surface **out);

/* The context owns its responder bridge until destruction. Pass a view already under root.
   The view must call ime_context_focus/blur as its host and window focus change. */
IME_EXPORT ime_result ime_macos_bind(ime_context *context, ime_macos_view_ref view, ime_macos_input_ref *out);

#ifdef __cplusplus
}
#endif

#endif
