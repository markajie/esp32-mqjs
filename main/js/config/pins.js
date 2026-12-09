/* Pin wiring configuration (editable per board, no firmware reflash).
 * Default values match the Moji2 ESP32-C5 board. Native modules currently use
 * the compiled board defaults; JS pin override for display/audio is on the
 * roadmap. This file is the single source of truth for wiring once enabled. */
var PINS = {
  display: { sclk: 0, cs: 3, rst: 1, d0: 9, d1: 8, d2: 7, d3: 6, backlight: 2,
             width: 360, height: 360, swap: 1, pclk_hz: 40000000 },
  i2c:     { sda: 26, scl: 27 },
  i2s:     { mclk: 25, ws: 24, bclk: 11, din: 12, dout: 23, pa: 5 },
  codec_addr: 0x18,
  led: 10, boot: 28
};
PINS;
