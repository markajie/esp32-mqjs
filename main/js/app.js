/* Audio test state machine driven by the /audio web page.
 * Page writes "record" to /data/audio_cmd.txt; this polls it, records 3s,
 * plays back, and writes state to /data/audio_state.txt for the page to show. */
var STATE = "/data/audio_state.txt";
var CMD = "/data/audio_cmd.txt";
fs.write(STATE, "idle");
function audioTick() {
  if (!fs.exists(CMD)) return;
  var cmd = fs.read(CMD);
  fs.remove(CMD);
  if (cmd.indexOf("record") < 0) return;
  fs.write(STATE, "recording");
  var s = audio.record(3000);
  fs.write(STATE, "playing");
  audio.play(s);
  fs.write(STATE, "done");
}
setInterval(audioTick, 300);
print("audio test page: http://192.168.1.17/audio");
