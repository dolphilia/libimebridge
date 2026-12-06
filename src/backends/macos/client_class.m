#include <ime/ime_macos.h>
#include <libcocoa/native.h>

@implementation IMEBridgeInputClient
@end

/* Keep the public Objective-C class symbol for existing compiled clients. */
libcocoa_ref ime_macos_client_class(void)
{
    return libcocoa_class_named("IMEBridgeInputClient");
}
