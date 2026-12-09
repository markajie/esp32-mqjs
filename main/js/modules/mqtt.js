/* MQTT peripheral module (on-demand). Built-in mqtt native.
 * Edit broker/client/topics, upload, reboot. No pins required. */
var MQTT_BROKER = "mqtt://broker.example.com:1883";
var MQTT_CLIENT = "moji2";
mqtt.onMessage(function (topic, payload) { print("mqtt:", topic, payload); });
mqtt.onConnect(function () { mqtt.subscribe("moji2/cmd", 0); mqtt.publish("moji2/hello", "online", 0); });
/* Uncomment to connect (needs a reachable broker):
 * mqtt.connect(MQTT_BROKER, MQTT_CLIENT); */
print("mqtt module ready (edit to connect)");
