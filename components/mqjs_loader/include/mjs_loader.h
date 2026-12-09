#pragma once
#include "mquickjs.h"

/* Load a JS module from littlefs: source (JS_Eval) or precompiled bytecode
 * (JS_LoadBytecode). Returns the evaluation result (the file's last expression
 * is its exports). Native hardware modules are built into the firmware. */
JSValue mjs_loader_js(JSContext *ctx, const char *path);

/* Register the JS-facing 'loader' global module (loader.js). */
void mjs_loader_init_module(JSContext *ctx);
