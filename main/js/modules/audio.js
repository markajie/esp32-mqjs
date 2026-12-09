/* Audio peripheral module (on-demand), JS-configurable pins.
 * Reads wiring from /data/std/config/pins.js and passes it to audio.init, so
 * changing pins.js rewires audio without reflashing firmware. */
var cfg = loader.js("/data/std/config/pins.js");
audio.init({
  mclk: cfg.i2s.mclk, ws: cfg.i2s.ws, bclk: cfg.i2s.bclk,
  din: cfg.i2s.din, dout: cfg.i2s.dout, pa: cfg.i2s.pa,
  i2c_sda: cfg.i2c.sda, i2c_scl: cfg.i2c.scl, codec_addr: cfg.codec_addr
});
audio.setVolume(60);
print("audio module ready, pins from config");
