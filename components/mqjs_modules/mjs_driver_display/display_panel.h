#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* Owns the direct esp_lcd panel path, the PSRAM framebuffer and the board
 * backlight.  The panel init table and gamma/inversion stay in the board
 * manager; this file only stages RGB565 bytes into an internal DMA buffer. */

esp_err_t display_panel_open(void);

/* JS-configurable wiring: create the QSPI ST77916 panel directly from these
 * pins (no board manager), so one firmware works on different C5 circuits. */
typedef struct {
    int sclk, cs, rst, d0, d1, d2, d3, backlight;
    int width, height;
    int swap;      /* 1 = byte-swap RGB565 for big-endian panel IO */
    int pclk_hz;   /* SPI pixel clock; 0 -> 40 MHz */
} display_pins_t;

esp_err_t display_panel_open_pins(const display_pins_t *pins);
bool display_panel_is_open(void);
uint16_t *display_panel_framebuffer(void);
uint16_t display_panel_width(void);
uint16_t display_panel_height(void);
esp_err_t display_panel_present(void);
esp_err_t display_panel_backlight(uint8_t percent);
