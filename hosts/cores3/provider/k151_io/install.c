#include "k151_io.h"
#include "quickjs.h"

void install_pins(JSContext *ctx);
void install_bus(JSContext *ctx);

void k151_io_install(void *context, JSContext *ctx)
{
    (void)context;
    install_bus(ctx);
    install_pins(ctx);
}
