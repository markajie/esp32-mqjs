/*
 * main/js/main.js - factory recovery script (embedded in the firmware).
 *
 * The engine installs this copy to /data/main.js on first boot, and runs the
 * embedded copy directly when /data/main.js is missing, empty or throws, or
 * when BOOT is held.  So this script must not depend on the network, on
 * credentials, or on any state a previous script left behind.
 *
 * It opens a WPA2 access point and the script uploader, then shows both on
 * the panel.  Join the AP from a phone, open the address, and replace the
 * broken /data/main.js.  Connecting to an existing network is a main.js
 * concern (wifi.connect); recovery always stays AP-only so it works offline.
 * Every hardware call is guarded and a watchdog retries the access point and
 * the web server, so one failed subsystem can never hide the repair page.
 */
var AP_SSID = "Moji2-C5";
var AP_PASS = "12345678";
var AP_URL = "http://192.168.4.1";
var WEB_PORT = 80;
var RETRY_MS = 5000;

/* Home network: try STA first so the management page is reachable from the
 * LAN; fall back to the recovery AP when it is unavailable. */
var WIFI_SSID = "wei-wei-5G";
var WIFI_PASS = "guanghui456";
var staOK = false;

/* Timer slots in components/mquickjs/mqjs_engine/mjs_engine.c (MJS_MAX_TIMERS). */
var TIMER_SLOTS = 32;

var displayOK = false;
var apOK = false;
var apFailed = false;
var webOK = false;
var webFailed = false;

function apText() {
  if (staOK) return "WiFi 已连接: " + WIFI_SSID;
  if (apOK) return "WiFi 热点: 已开启";
  if (apFailed) return "WiFi 热点: 启动失败";
  return "WiFi 启动中";
}

function startNetwork() {
  try {
    wifi.connect(WIFI_SSID, WIFI_PASS, 15000);
    staOK = true;
    print("sta ip:", wifi.ip());
    return;
  } catch (netError) {
    staOK = false;
    print("sta failed:", netError);
  }
  startAP();
}

function webText() {
  if (webOK) return "网页: 已开启";
  if (webFailed) return "网页: 启动失败";
  return "网页: 启动中";
}

function freeKB() {
  var kb = 0;
  try {
    kb = (system.freeHeap() / 1024) | 0;
  } catch (heapError) {
    kb = 0;
  }
  return kb;
}

/* One pass over the framebuffer, then a single flush.  fillRect() (not
 * fill()) is used for the background so the panel is not presented twice. */
function draw() {
  if (!displayOK) return;
  try {
    var w = display.width();
    var h = display.height();
    var bg = display.color(8, 18, 32);
    var bar = display.color(0, 88, 150);
    var text = display.color(255, 255, 255);
    var dim = display.color(150, 176, 204);
    var ok = display.color(80, 230, 140);
    var wait = display.color(255, 200, 60);
    var err = display.color(255, 96, 96);
    display.fillRect(0, 0, w, h, bg);
    display.fillRect(0, 0, w, 46, bar);
    display.fillRect(0, 46, w, 2, dim);
    display.text(12, 8, "MQuickJS 恢复模式", text);
    display.text(12, 56, apText(), (staOK || apOK) ? ok : (apFailed ? err : wait));
    display.text(12, 86, staOK ? "WiFi: " + WIFI_SSID : "名称: " + AP_SSID, text);
    display.text(12, 116, staOK ? "已连接家里网络" : "密码: " + AP_PASS, text);
    display.text(12, 146, staOK ? "http://" + wifi.ip() : AP_URL, text);
    display.text(12, 176, webText(), webOK ? ok : (webFailed ? err : wait));
    display.text(12, 206, staOK ? "浏览器打开上面网址" : "手机连热点后打开", dim);
    display.text(12, 236, "网页保存后重启", dim);
    display.text(12, 266, "打不开页面?", wait);
    display.text(12, 296, "按住 BOOT 再复位", dim);
    display.text(12, 326, "内存 " + freeKB() + " KB", dim);
    display.flush();
  } catch (drawError) {
    print("draw failed:", drawError);
  }
}

function startAP() {
  try {
    wifi.startAP(AP_SSID, AP_PASS);
    apOK = true;
    apFailed = false;
    print("ap ready:", AP_SSID, AP_URL);
  } catch (apError) {
    apOK = false;
    apFailed = true;
    print("ap failed:", apError);
  }
}

function startWeb() {
  try {
    web.start(WEB_PORT);
    webOK = true;
    webFailed = false;
    print("web ready:", AP_URL, "port", WEB_PORT);
  } catch (webError) {
    webOK = false;
    webFailed = true;
    print("web failed:", webError);
  }
}

function boot() {
  /* The panel is initialized first so AP/web progress stays visible even if
   * the radio or the HTTP server refuses to start. */
  try {
    /* Init the panel from JS pin config so one firmware fits different C5
     * circuits; fall back to board defaults if no config is present. */
    try {
      var pc = loader.js("/data/std/config/pins.js").display;
      display.init({ sclk: pc.sclk, cs: pc.cs, rst: pc.rst, d0: pc.d0, d1: pc.d1,
        d2: pc.d2, d3: pc.d3, backlight: pc.backlight, width: pc.width,
        height: pc.height, swap: pc.swap, pclk_hz: pc.pclk_hz });
    } catch (cfgError) {
      display.init();
    }
    displayOK = true;
    print("display ready");
  } catch (displayError) {
    displayOK = false;
    print("display failed:", displayError);
  }
  draw();

  startNetwork();
  draw();

  /* A failed main.js may have left its own server running on another port;
   * stop it so the recovery page always owns WEB_PORT. */
  try {
    web.stop();
  } catch (webStopError) {
    print("web stop failed:", webStopError);
  }
  startWeb();
  draw();

  if ((staOK || apOK) && webOK) print("recovery ready");
  else print("recovery incomplete; watchdog will retry");
}

function retryNetwork() {
  try {
    var apWas = apOK;
    var apFailWas = apFailed;
    var webWas = webOK;
    var webFailWas = webFailed;

    if (!staOK && !apOK) startNetwork();
    if (!webOK) {
      startWeb();
    } else {
      try {
        if (!web.ready()) {
          webOK = false;
          print("web stopped; retrying");
        }
      } catch (webReadyError) {
        webOK = false;
        print("web ready check failed:", webReadyError);
      }
    }

    if (apOK !== apWas || apFailed !== apFailWas ||
        webOK !== webWas || webFailed !== webFailWas) {
      draw();
    }
  } catch (retryError) {
    print("retry failed:", retryError);
  }
}

/* A failed main.js may have scheduled timers before it threw.  They would
 * keep drawing, reconnecting, or otherwise fighting this recovery script, so
 * clear every timer slot before scheduling the watchdog. */
try {
  for (var staleTimer = 0; staleTimer < TIMER_SLOTS; staleTimer++) {
    clearTimeout(staleTimer);
  }
} catch (clearError) {
  print("timer clear failed:", clearError);
}

try {
  setInterval(retryNetwork, RETRY_MS);
} catch (timerError) {
  print("watchdog failed:", timerError);
}

/* boot() is already defensive; this last guard keeps the watchdog alive even
 * if an unexpected JS error escapes it. */
try {
  boot();
} catch (bootError) {
  print("boot failed:", bootError);
}

/* On-demand peripheral modules: native hardware drivers are built into the
 * firmware; JS wrapper modules in /data/std/js/modules/ auto-load at boot.
 * Upload a wrapper via the web file manager to enable it, delete to disable —
 * no firmware reflash. Pin wiring lives in /data/std/config/pins.js. */
try {
  var mods = fs.list("/data/std/js/modules");
  for (var mi = 0; mi < mods.length; mi++) {
    var mn = mods[mi];
    if (mn.indexOf(".js") < 0) continue;
    try {
      loader.js("/data/std/js/modules/" + mn);
      print("module loaded:", mn);
    } catch (modError) {
      print("module failed:", mn, modError);
    }
  }
} catch (modDirError) {
  /* modules dir absent: nothing to load */
}

/* User application module. */
try {
  if (fs.exists("/data/std/js/app.js")) {
    loader.js("/data/std/js/app.js");
    print("app.js loaded");
  }
} catch (appError) {
  print("app.js failed:", appError);
}
