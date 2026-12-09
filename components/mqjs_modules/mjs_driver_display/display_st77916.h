#pragma once
#include "esp_lcd_st77916.h"
/* Vendor init sequence (QSPI) for direct JS-pin panel creation. */
const st77916_vendor_config_t *display_st77916_vendor_config(void);
