// Bluetooth keyboard and mouse (bt.cpp; the classic512-bt build).
#pragma once
#ifdef TINYMAC_BT
#include <NimBLEAddress.h>

enum BtKind { BT_UNKNOWN, BT_KEYBOARD, BT_MOUSE };
struct BtDevice {
    char name[32];
    NimBLEAddress addr;
    BtKind kind;
    int rssi;
    bool paired;
};

int bt_scan(BtDevice *out, int max, uint32_t ms);  // keyboards and mice in range
uint32_t bt_new_passkey();                          // the number to type on the keyboard while pairing
bool bt_pair(const BtDevice &d, BtKind *kind);     // connects, pairs and starts its reports
void bt_forget(const BtDevice &d);
int bt_connected();
#endif
