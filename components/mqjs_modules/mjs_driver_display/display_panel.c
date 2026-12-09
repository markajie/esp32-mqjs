#include "display_panel.h"

#include <string.h>

#include "esp_board_manager_includes.h"
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "display_st77916.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "mjs_display";

#define DISPLAY_STRIP_BYTES (4 * 1024)

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static uint16_t *s_framebuffer;
static uint8_t *s_strip;
static size_t s_strip_bytes;
static uint16_t s_width;
static uint16_t s_height;
static bool s_swap_rgb565;
static SemaphoreHandle_t s_flush_done;
static periph_ledc_handle_t *s_backlight;
static uint32_t s_backlight_max_duty;
/* Direct LEDC backlight for the JS-pin path (no board manager). */
static bool s_bl_direct;
static ledc_mode_t s_bl_speed_mode;
static ledc_channel_t s_bl_channel;

static bool display_panel_color_done(esp_lcd_panel_io_handle_t io,
                                     esp_lcd_panel_io_event_data_t *edata,
                                     void *user_ctx)
{
    (void)io;
    (void)edata;
    (void)user_ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_flush_done, &woken);
    return woken == pdTRUE;
}

esp_err_t display_panel_open(void)
{
    if (s_panel != NULL) {
        return ESP_OK;
    }

    esp_err_t err = esp_board_manager_init_device_by_name(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "display device init failed: %s", esp_err_to_name(err));
        return err;
    }

    void *handle = NULL;
    void *config = NULL;
    ESP_RETURN_ON_ERROR(esp_board_manager_get_device_handle(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, &handle),
                        TAG, "get display handle failed");
    ESP_RETURN_ON_ERROR(esp_board_manager_get_device_config(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, &config),
                        TAG, "get display config failed");

    dev_display_lcd_handles_t *lcd_handles = (dev_display_lcd_handles_t *)handle;
    dev_display_lcd_config_t *lcd_config = (dev_display_lcd_config_t *)config;
    ESP_RETURN_ON_FALSE(lcd_handles != NULL && lcd_config != NULL && lcd_handles->panel_handle != NULL,
                        ESP_ERR_INVALID_STATE, TAG, "invalid display handles");
    ESP_RETURN_ON_FALSE(lcd_config->bits_per_pixel == 16,
                        ESP_ERR_NOT_SUPPORTED, TAG, "unsupported panel depth: %u",
                        (unsigned)lcd_config->bits_per_pixel);

    s_panel = lcd_handles->panel_handle;
    s_io = lcd_handles->io_handle;
    s_width = lcd_config->lcd_width;
    s_height = lcd_config->lcd_height;
    /* RAW RGB565 pixels are little-endian; big-endian panel IO needs a swap. */
    s_swap_rgb565 = lcd_config->data_endian == LCD_RGB_DATA_ENDIAN_BIG;

    size_t framebuffer_bytes = (size_t)s_width * (size_t)s_height * sizeof(uint16_t);
    s_framebuffer = heap_caps_malloc(framebuffer_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_framebuffer == NULL) {
        s_framebuffer = heap_caps_malloc(framebuffer_bytes, MALLOC_CAP_8BIT);
    }
    ESP_RETURN_ON_FALSE(s_framebuffer != NULL, ESP_ERR_NO_MEM, TAG,
                        "framebuffer allocation failed: %u bytes", (unsigned)framebuffer_bytes);
    memset(s_framebuffer, 0, framebuffer_bytes);

    size_t row_bytes = (size_t)s_width * sizeof(uint16_t);
    s_strip_bytes = DISPLAY_STRIP_BYTES;
    if (s_strip_bytes < row_bytes) {
        s_strip_bytes = row_bytes;
    }
    s_strip = heap_caps_malloc(s_strip_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (s_strip == NULL && s_strip_bytes > row_bytes) {
        s_strip_bytes = row_bytes;
        s_strip = heap_caps_malloc(s_strip_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    }
    ESP_RETURN_ON_FALSE(s_strip != NULL, ESP_ERR_NO_MEM, TAG,
                        "DMA strip allocation failed: %u bytes", (unsigned)s_strip_bytes);

    s_flush_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_flush_done != NULL, ESP_ERR_NO_MEM, TAG, "flush semaphore allocation failed");

    esp_lcd_panel_io_callbacks_t callbacks = {
        .on_color_trans_done = display_panel_color_done,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(s_io, &callbacks, NULL),
                        TAG, "register panel IO callbacks failed");

    /* Paint black once before the backlight comes up: the panel's GRAM is
     * undefined after reset, and lighting it first would flash noise. */
    err = display_panel_present();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "initial black frame failed: %s", esp_err_to_name(err));
    }

    /* board_init() normally claimed this already; "already initialized" is not
     * a failure, so resolve the handle unconditionally. */
    (void)esp_board_manager_init_device_by_name(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS);
    void *backlight_handle = NULL;
    periph_ledc_config_t *backlight_config = NULL;
    if (esp_board_manager_get_device_handle(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS, &backlight_handle) == ESP_OK &&
        backlight_handle != NULL &&
        esp_board_periph_get_config(ESP_BOARD_PERIPH_NAME_LEDC_BACKLIGHT, (void **)&backlight_config) == ESP_OK &&
        backlight_config != NULL) {
        s_backlight = (periph_ledc_handle_t *)backlight_handle;
        s_backlight_max_duty = (1u << (unsigned)backlight_config->duty_resolution) - 1u;
    }

    err = display_panel_backlight(100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "backlight init failed: %s", esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "direct esp_lcd ready: %ux%u, strip=%u, swap=%d",
             s_width, s_height, (unsigned)s_strip_bytes, (int)s_swap_rgb565);
    return ESP_OK;
}

esp_err_t display_panel_open_pins(const display_pins_t *p)
{
    if (s_panel != NULL) {
        return ESP_OK;
    }
    if (p == NULL || p->width <= 0 || p->height <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    /* QSPI bus: four data lines + clock, pins from JS config. */
    spi_bus_config_t bus_cfg = {
        .data0_io_num = p->d0,
        .data1_io_num = p->d1,
        .data2_io_num = p->d2,
        .data3_io_num = p->d3,
        .sclk_io_num = p->sclk,
        .max_transfer_sz = (int)((size_t)p->width * p->height * 2 + 8),
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi bus init: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = p->cs,
        .dc_gpio_num = -1,
        .spi_mode = 0,
        .pclk_hz = p->pclk_hz > 0 ? p->pclk_hz : 40 * 1000 * 1000,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .trans_queue_depth = 10,
        .flags = { .quad_mode = true },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &s_io),
                        TAG, "panel io spi failed");

    esp_lcd_panel_dev_config_t dev_cfg = {
        .reset_gpio_num = p->rst,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = (void *)display_st77916_vendor_config(),
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st77916(s_io, &dev_cfg, &s_panel),
                        TAG, "new st77916 failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "panel reset failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "panel init failed");
    esp_lcd_panel_disp_on_off(s_panel, true);

    s_width = (uint16_t)p->width;
    s_height = (uint16_t)p->height;
    s_swap_rgb565 = p->swap != 0;

    size_t framebuffer_bytes = (size_t)s_width * s_height * sizeof(uint16_t);
    s_framebuffer = heap_caps_malloc(framebuffer_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_framebuffer == NULL) {
        s_framebuffer = heap_caps_malloc(framebuffer_bytes, MALLOC_CAP_8BIT);
    }
    ESP_RETURN_ON_FALSE(s_framebuffer != NULL, ESP_ERR_NO_MEM, TAG, "framebuffer alloc failed");
    memset(s_framebuffer, 0, framebuffer_bytes);

    size_t row_bytes = (size_t)s_width * sizeof(uint16_t);
    s_strip_bytes = DISPLAY_STRIP_BYTES;
    if (s_strip_bytes < row_bytes) {
        s_strip_bytes = row_bytes;
    }
    s_strip = heap_caps_malloc(s_strip_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (s_strip == NULL && s_strip_bytes > row_bytes) {
        s_strip_bytes = row_bytes;
        s_strip = heap_caps_malloc(s_strip_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    }
    ESP_RETURN_ON_FALSE(s_strip != NULL, ESP_ERR_NO_MEM, TAG, "strip alloc failed");

    s_flush_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_flush_done != NULL, ESP_ERR_NO_MEM, TAG, "semaphore failed");
    esp_lcd_panel_io_callbacks_t callbacks = { .on_color_trans_done = display_panel_color_done };
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(s_io, &callbacks, NULL),
                        TAG, "io callbacks failed");

    err = display_panel_present();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "initial black frame: %s", esp_err_to_name(err));
    }

    /* Direct LEDC backlight on the JS-configured pin. */
    if (p->backlight >= 0) {
        ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = LEDC_TIMER_10_BIT,
            .timer_num = LEDC_TIMER_0,
            .freq_hz = 5000,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ledc_timer_config(&timer);
        ledc_channel_config_t chan = {
            .gpio_num = p->backlight,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_0,
            .timer_sel = LEDC_TIMER_0,
            .duty = 0,
            .hpoint = 0,
        };
        ledc_channel_config(&chan);
        s_bl_direct = true;
        s_bl_speed_mode = LEDC_LOW_SPEED_MODE;
        s_bl_channel = LEDC_CHANNEL_0;
        s_backlight_max_duty = (1u << 10) - 1u;
        display_panel_backlight(100);
    }

    ESP_LOGI(TAG, "JS-pin esp_lcd ready: %ux%u, strip=%u, swap=%d",
             s_width, s_height, (unsigned)s_strip_bytes, (int)s_swap_rgb565);
    return ESP_OK;
}

bool display_panel_is_open(void)
{
    return s_panel != NULL;
}

uint16_t *display_panel_framebuffer(void)
{
    return s_framebuffer;
}

uint16_t display_panel_width(void)
{
    return s_width;
}

uint16_t display_panel_height(void)
{
    return s_height;
}

esp_err_t display_panel_present(void)
{
    if (s_panel == NULL || s_framebuffer == NULL || s_strip == NULL || s_flush_done == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const size_t row_bytes = (size_t)s_width * sizeof(uint16_t);
    size_t rows = s_strip_bytes / row_bytes;
    if (rows == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (rows > s_height) {
        rows = s_height;
    }

    for (uint16_t y = 0; y < s_height; y += (uint16_t)rows) {
        size_t chunk_rows = s_height - y;
        if (chunk_rows > rows) {
            chunk_rows = rows;
        }
        const uint16_t *src = s_framebuffer + (size_t)y * s_width;
        size_t pixels = chunk_rows * s_width;

        if (s_swap_rgb565) {
            uint16_t *dst = (uint16_t *)s_strip;
            for (size_t i = 0; i < pixels; i++) {
                dst[i] = __builtin_bswap16(src[i]);
            }
        } else {
            memcpy(s_strip, src, pixels * sizeof(uint16_t));
        }

        esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, y, s_width, (uint16_t)(y + chunk_rows), s_strip);
        if (err != ESP_OK) {
            return err;
        }
        if (xSemaphoreTake(s_flush_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
    }
    return ESP_OK;
}

esp_err_t display_panel_backlight(uint8_t percent)
{
    ledc_mode_t mode;
    ledc_channel_t channel;
    if (s_bl_direct) {
        mode = s_bl_speed_mode;
        channel = s_bl_channel;
    } else if (s_backlight != NULL) {
        mode = s_backlight->speed_mode;
        channel = s_backlight->channel;
    } else {
        return ESP_ERR_INVALID_STATE;
    }
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (s_backlight_max_duty * (uint32_t)percent) / 100u;
    ESP_RETURN_ON_ERROR(ledc_set_duty(mode, channel, duty),
                        TAG, "set backlight duty failed");
    ESP_RETURN_ON_ERROR(ledc_update_duty(mode, channel),
                        TAG, "update backlight duty failed");
    return ESP_OK;
}
