// Bluetooth keyboard and mouse (bt_keyboard=on): a BLE HID host on NimBLE.
#ifdef TINYMAC_BT
#include <NimBLEDevice.h>
#include "classic.h"

void bt_begin()
{
    NimBLEDevice::init("Tiny Mac");
    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    scan->start(5000, false);
    Serial.printf("[bt] up, scanning; heap free %u largest %u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap());
}
#endif  // TINYMAC_BT
