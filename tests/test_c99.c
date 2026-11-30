#include <ime/ime.h>

int main(void)
{
    const ime_config config = {sizeof(config), IME_BACKEND_NONE};
    ime_runtime *runtime = NULL;
    ime_surface *surface = NULL;
    if (ime_runtime_create(&config, &runtime) != IME_OK) {
        return 1;
    }
    if (ime_surface_create(runtime, &surface) != IME_OK) {
        ime_runtime_destroy(runtime);
        return 1;
    }
    return ime_surface_destroy(surface) != IME_OK || ime_runtime_destroy(runtime) != IME_OK;
}
