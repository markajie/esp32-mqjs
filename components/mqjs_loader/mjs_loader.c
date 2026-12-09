/*
 * JS module loader for /std.
 *
 * Loads user/peripheral JS modules from littlefs: source (JS_Eval) or
 * precompiled MQuickJS bytecode (JS_LoadBytecode). Native hardware modules
 * are built into the firmware; functionality is added as JS modules managed
 * through the web file manager.
 */
#include "mjs_loader.h"

#include <stdlib.h>

#include "esp_log.h"
#include "mjs_engine.h"

#define TAG "loader"

/* Bytecode buffers must live as long as the JSContext; keep them allocated. */
typedef struct js_buf {
    uint8_t *buf;
    struct js_buf *next;
} js_buf_t;

static js_buf_t *s_js_bufs;

JSValue mjs_loader_js(JSContext *ctx, const char *path)
{
    size_t len = 0;
    uint8_t *buf = mjs_read_file(path, &len);
    if (!buf)
        return mjs_throw(ctx, "cannot read %s", path);
    mjs_eval_begin();
    if (JS_IsBytecode(buf, len)) {
        js_buf_t *keep = malloc(sizeof(js_buf_t));
        if (!keep) {
            free(buf);
            return JS_ThrowOutOfMemory(ctx);
        }
        keep->buf = buf;
        keep->next = s_js_bufs;
        s_js_bufs = keep;
        if (JS_RelocateBytecode(ctx, buf, (uint32_t)len) != 0)
            return mjs_throw(ctx, "%s: bytecode relocate failed", path);
        JSValue fn = JS_LoadBytecode(ctx, buf);
        if (JS_IsException(fn))
            return fn;
        return JS_Run(ctx, fn);
    }
    JSValue ret = JS_Eval(ctx, (const char *)buf, len, path, JS_EVAL_RETVAL);
    free(buf);
    return ret;
}

static JSValue js_js(JSContext *ctx, JSValue *this_val, int argc,
                     JSValue *argv, void *opaque)
{
    (void)this_val; (void)opaque;
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "loader.js(path)");
    JSCStringBuf sbuf;
    const char *path = JS_ToCString(ctx, argv[0], &sbuf);
    if (!path)
        return JS_EXCEPTION;
    return mjs_loader_js(ctx, path);
}

void mjs_loader_init_module(JSContext *ctx)
{
    mjs_module_begin(ctx, "loader");
    mjs_module_add_fn(ctx, "loader", "js", js_js, NULL);
}
