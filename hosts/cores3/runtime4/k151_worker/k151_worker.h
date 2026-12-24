#pragma once
struct JSContext;
void worker_install(void *context, struct JSContext *ctx);
void worker_frame(void *context);
