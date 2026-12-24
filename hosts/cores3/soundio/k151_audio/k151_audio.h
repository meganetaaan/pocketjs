#pragma once
#include <stdbool.h>
bool k151_audio_wait(unsigned ticks);
struct JSContext;
void k151_audio_install(void *context, struct JSContext *ctx);
void k151_audio_dispatch(void *context);
