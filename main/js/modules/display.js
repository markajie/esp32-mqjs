/* Display peripheral module (on-demand), JS-configurable pins.
 * Reads wiring from /data/std/config/pins.js and passes it to display.init,
 * so changing pins.js rewires the panel without reflashing firmware. */
var cfg = loader.js("/data/std/config/pins.js");
var d = cfg.display;
display.init({
  sclk: d.sclk, cs: d.cs, rst: d.rst,
  d0: d.d0, d1: d.d1, d2: d.d2, d3: d.d3,
  backlight: d.backlight, width: d.width, height: d.height,
  swap: d.swap, pclk_hz: d.pclk_hz
});
var w = display.width(), h = display.height();
display.fill(display.color(8, 18, 32));
display.text(12, 12, "display module", display.color(80, 230, 140));
display.text(12, 40, w + "x" + h + " (pins.js)", display.color(150, 176, 204));
display.flush();
print("display module ready", w + "x" + h, "pins from config");
