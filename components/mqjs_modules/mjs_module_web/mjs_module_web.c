#include "mjs_module_web.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mjs_engine.h"

#define TAG "web"
#define MAX_JS (256 * 1024)
#define MAX_UPLOAD (4 * 1024 * 1024)

/* File manager UI embedded from manager.html (target_add_binary_data). */
extern const uint8_t _binary_manager_html_start[];
extern const uint8_t _binary_manager_html_end[];
extern const uint8_t _binary_audio_html_start[];
extern const uint8_t _binary_audio_html_end[];

static httpd_handle_t s_server;
static esp_timer_handle_t s_reboot_timer;

static void reboot_cb(void *arg) { (void)arg; esp_restart(); }

static void schedule_reboot(void)
{
    if (!s_reboot_timer) {
        const esp_timer_create_args_t args = { .callback = reboot_cb, .name = "web_reboot" };
        if (esp_timer_create(&args, &s_reboot_timer) != ESP_OK)
            return;
    }
    esp_timer_start_once(s_reboot_timer, 1000 * 1000);
}

static bool path_ok(const char *p)
{
    if (!p || strncmp(p, "/data", 5) != 0)
        return false;
    if (p[5] != 0 && p[5] != '/')
        return false;
    if (strstr(p, ".."))
        return false;
    return true;
}

static bool query_param(httpd_req_t *req, const char *key, char *out, size_t outlen)
{
    char q[256];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK)
        return false;
    if (httpd_query_key_value(q, key, out, outlen) != ESP_OK)
        return false;
    /* httpd_query_key_value does not percent-decode; the browser UI sends
     * encodeURIComponent paths (/ -> %2F), so decode in place. */
    char *o = out;
    for (char *s = out; *s; ) {
        if (*s == '%' && s[1] && s[2]) {
            int hi = -1, lo = -1;
            char a = s[1], b = s[2];
            hi = (a >= '0' && a <= '9') ? a - '0' : (a >= 'a' && a <= 'f') ? a - 'a' + 10 : (a >= 'A' && a <= 'F') ? a - 'A' + 10 : -1;
            lo = (b >= '0' && b <= '9') ? b - '0' : (b >= 'a' && b <= 'f') ? b - 'a' + 10 : (b >= 'A' && b <= 'F') ? b - 'A' + 10 : -1;
            if (hi >= 0 && lo >= 0) {
                *o++ = (char)(hi * 16 + lo);
                s += 3;
                continue;
            }
        }
        if (*s == '+') {
            *o++ = ' ';
            s++;
            continue;
        }
        *o++ = *s++;
    }
    *o = 0;
    return true;
}

static esp_err_t send_json(httpd_req_t *req, const char *s)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, s);
}

static esp_err_t api_list(httpd_req_t *req)
{
    char path[128] = "/data";
    query_param(req, "path", path, sizeof(path));
    if (!path_ok(path))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    DIR *d = opendir(path);
    if (!d)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "cannot open dir");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, "[");
    struct dirent *ent;
    bool first = true;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
            continue;
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
        struct stat st;
        long long sz = 0;
        bool isdir = false;
        if (stat(full, &st) == 0) {
            sz = (long long)st.st_size;
            isdir = S_ISDIR(st.st_mode);
        }
        char line[512];
        snprintf(line, sizeof(line), "%s{\"name\":\"%s\",\"size\":%lld,\"dir\":%s}",
                 first ? "" : ",", ent->d_name, sz, isdir ? "true" : "false");
        httpd_resp_sendstr_chunk(req, line);
        first = false;
    }
    closedir(d);
    httpd_resp_sendstr_chunk(req, "]");
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

static esp_err_t api_file(httpd_req_t *req)
{
    char path[128];
    if (!query_param(req, "path", path, sizeof(path)) || !path_ok(path))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    size_t len = 0;
    uint8_t *buf = mjs_read_file(path, &len);
    if (!buf)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment");
    esp_err_t err = httpd_resp_send(req, (const char *)buf, len);
    free(buf);
    return err;
}

static esp_err_t recv_body(httpd_req_t *req, char **out, size_t *outlen)
{
    if (req->content_len <= 0 || req->content_len > MAX_UPLOAD)
        return ESP_ERR_INVALID_SIZE;
    char *body = malloc(req->content_len + 1);
    if (!body)
        return ESP_ERR_NO_MEM;
    size_t got = 0;
    while (got < (size_t)req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (n <= 0) {
            free(body);
            return ESP_FAIL;
        }
        got += (size_t)n;
    }
    body[got] = 0;
    *out = body;
    *outlen = got;
    return ESP_OK;
}

static esp_err_t api_upload(httpd_req_t *req)
{
    char path[128];
    if (!query_param(req, "path", path, sizeof(path)) || !path_ok(path))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    char *body = NULL;
    size_t got = 0;
    if (recv_body(req, &body, &got) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    bool ok = mjs_write_file(path, body, got);
    free(body);
    if (!ok)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
    ESP_LOGI(TAG, "uploaded %s (%u bytes)", path, (unsigned)got);
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t api_delete(httpd_req_t *req)
{
    char path[128];
    if (!query_param(req, "path", path, sizeof(path)) || !path_ok(path))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    bool ok = remove(path) == 0;
    ESP_LOGI(TAG, "delete %s: %d", path, ok);
    return send_json(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_mkdir(httpd_req_t *req)
{
    char path[128];
    if (!query_param(req, "path", path, sizeof(path)) || !path_ok(path))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    bool ok = mkdir(path, 0755) == 0;
    return send_json(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_rename(httpd_req_t *req)
{
    char from[128], to[128];
    if (!query_param(req, "from", from, sizeof(from)) ||
        !query_param(req, "to", to, sizeof(to)) ||
        !path_ok(from) || !path_ok(to))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad path");
    bool ok = rename(from, to) == 0;
    return send_json(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_reboot(httpd_req_t *req)
{
    (void)req;
    schedule_reboot();
    return send_json(req, "{\"ok\":true,\"rebooting\":true}");
}

static esp_err_t audio_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    size_t len = (size_t)(_binary_audio_html_end - _binary_audio_html_start);
    return httpd_resp_send(req, (const char *)_binary_audio_html_start, len);
}

static esp_err_t manager_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    size_t len = (size_t)(_binary_manager_html_end - _binary_manager_html_start);
    return httpd_resp_send(req, (const char *)_binary_manager_html_start, len);
}

/* ---- main.js editor ----------------------------------------------------- */

static uint8_t *read_script(size_t *len)
{
    *len = 0;
    return mjs_read_file("/data/main.js", len);
}

static char *html_escape(const char *s, size_t len)
{
    if (!s) len = 0;
    if (len > MAX_JS) len = MAX_JS;
    char *out = malloc(len * 6 + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        switch (s[i]) {
        case '&': memcpy(out + j, "&amp;", 5); j += 5; break;
        case '<': memcpy(out + j, "&lt;", 4); j += 4; break;
        case '>': memcpy(out + j, "&gt;", 4); j += 4; break;
        case '"': memcpy(out + j, "&quot;", 6); j += 6; break;
        case '\'': memcpy(out + j, "&#39;", 5); j += 5; break;
        default: out[j++] = s[i]; break;
        }
    }
    out[j] = 0;
    return out;
}

static const char HTML_HEAD[] =
    "<!doctype html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>MQuickJS main.js</title><style>"
    "body{font-family:system-ui,sans-serif;margin:1.5rem;background:#111;color:#eee}"
    "textarea{width:100%;height:62vh;background:#1b1b1b;color:#d4d4d4;"
    "font:13px/1.4 monospace;border:1px solid #444;padding:.6rem;box-sizing:border-box}"
    "button{padding:.6rem 1rem;margin:.4rem .4rem 0 0;font-size:1rem;cursor:pointer}"
    "a{color:#6cf}#s{white-space:pre-wrap;color:#8f8}</style></head><body>"
    "<h2>MQuickJS <small>/data/main.js</small></h2>"
    "<p><a href=\"/\">← 文件管理</a> · Save writes main.js and reboots. Delete restores the built-in recovery script.</p>"
    "<textarea id=\"c\">";

static const char HTML_TAIL[] =
    "</textarea><br><button onclick=\"save()\">Save &amp; reboot</button>"
    "<button onclick=\"reset()\">Delete main.js &amp; reboot</button>"
    "<pre id=\"s\"></pre><script>"
    "const t=document.getElementById('c'),s=document.getElementById('s');"
    "async function save(){const r=await fetch('/save',{method:'POST',body:t.value});s.textContent=await r.text();}"
    "async function reset(){if(!confirm('Delete /data/main.js?'))return;"
    "const r=await fetch('/reset',{method:'POST'});s.textContent=await r.text();}"
    "</script></body></html>";

static esp_err_t editor_get(httpd_req_t *req)
{
    size_t len = 0;
    uint8_t *code = read_script(&len);
    char *esc = html_escape((const char *)code, len);
    free(code);
    if (esc == NULL)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, HTML_HEAD);
    httpd_resp_sendstr_chunk(req, esc);
    httpd_resp_sendstr_chunk(req, HTML_TAIL);
    httpd_resp_sendstr_chunk(req, NULL);
    free(esc);
    return ESP_OK;
}

static esp_err_t save_post(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > MAX_JS)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty or too large");
    char *body = NULL;
    size_t got = 0;
    if (recv_body(req, &body, &got) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "receive failed");
    if (!mjs_write_file("/data/main.js", body, got)) {
        free(body);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
    }
    ESP_LOGI(TAG, "saved /data/main.js (%u bytes)", (unsigned)got);
    free(body);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "saved; rebooting...");
    schedule_reboot();
    return ESP_OK;
}

static esp_err_t reset_post(httpd_req_t *req)
{
    remove("/data/main.js");
    ESP_LOGI(TAG, "removed /data/main.js");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "main.js deleted; rebooting...");
    schedule_reboot();
    return ESP_OK;
}

static esp_err_t web_hw_start(int port)
{
    if (s_server)
        return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = port;
    cfg.max_uri_handlers = 14;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err));
        return err;
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/", .method = HTTP_GET, .handler = manager_get },
        { .uri = "/audio", .method = HTTP_GET, .handler = audio_get },
        { .uri = "/editor", .method = HTTP_GET, .handler = editor_get },
        { .uri = "/save", .method = HTTP_POST, .handler = save_post },
        { .uri = "/reset", .method = HTTP_POST, .handler = reset_post },
        { .uri = "/api/list", .method = HTTP_GET, .handler = api_list },
        { .uri = "/api/file", .method = HTTP_GET, .handler = api_file },
        { .uri = "/api/upload", .method = HTTP_POST, .handler = api_upload },
        { .uri = "/api/delete", .method = HTTP_POST, .handler = api_delete },
        { .uri = "/api/mkdir", .method = HTTP_POST, .handler = api_mkdir },
        { .uri = "/api/rename", .method = HTTP_POST, .handler = api_rename },
        { .uri = "/api/reboot", .method = HTTP_POST, .handler = api_reboot },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        err = httpd_register_uri_handler(s_server, &uris[i]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s: %s", uris[i].uri, esp_err_to_name(err));
            httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }
    ESP_LOGI(TAG, "listening on port %d", port);
    return ESP_OK;
}

static int arg_int(JSContext *ctx, int argc, JSValue *argv, int idx, int def)
{
    int v = def;
    if (idx < argc)
        JS_ToInt32(ctx, &v, argv[idx]);
    return v;
}

static JSValue js_start(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv, void *opaque)
{
    (void)this_val; (void)opaque;
    int port = arg_int(ctx, argc, argv, 0, 80);
    if (port < 1 || port > 65535)
        return JS_ThrowRangeError(ctx, "web.start(port)");
    esp_err_t err = web_hw_start(port);
    if (err != ESP_OK)
        return mjs_throw(ctx, "web start: %s", esp_err_to_name(err));
    return JS_NewInt32(ctx, port);
}

static JSValue js_stop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv, void *opaque)
{
    (void)ctx; (void)this_val; (void)argc; (void)argv; (void)opaque;
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    return JS_TRUE;
}

static JSValue js_ready(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv, void *opaque)
{
    (void)ctx; (void)this_val; (void)argc; (void)argv; (void)opaque;
    return JS_NewBool(s_server != NULL);
}

void mjs_module_web_init(JSContext *ctx)
{
    mjs_module_begin(ctx, "web");
    mjs_module_add_fn(ctx, "web", "start", js_start, NULL);
    mjs_module_add_fn(ctx, "web", "stop", js_stop, NULL);
    mjs_module_add_fn(ctx, "web", "ready", js_ready, NULL);
}
