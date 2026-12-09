/* WebSocket peripheral module (on-demand). Built-in ws native. No pins. */
var WS_URL = "ws://echo.example.com:80";
ws.onMessage(function (msg) { print("ws:", msg); });
/* Uncomment to connect: ws.connect(WS_URL); */
print("ws module ready (edit to connect)");
