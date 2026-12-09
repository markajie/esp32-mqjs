/* BLE peripheral module (on-demand). Built-in ble native (NimBLE UART). No pins. */
ble.init("Moji2-BLE");
ble.onReceive(function (data) { print("ble rx:", data); });
print("ble module ready:", ble.address());
