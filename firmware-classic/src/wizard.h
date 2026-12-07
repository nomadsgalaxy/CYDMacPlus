// The on-screen Wi-Fi wizard (wizard.cpp), run before the Mac starts.
#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>

void wizard_run(TFT_eSPI &tft);        // choose a network, join, pick a town, show the address
void wizard_show_address();            // the 10-second "Connected" screen
bool wizard_join_saved(TFT_eSPI &tft); // boot with a saved network: join it (up to 60 s)
bool wizard_keypad(const char *title, String &text, bool secret, const char *ok_label, const char *cancel_label);
void wizard_service();
void wizard_touch_check(TFT_eSPI &tft);  // first boot: does the touch calibration look right?
void wizard_window(TFT_eSPI &tft, const char *title);  // a classic window with the logo in its title bar                 // test hooks while a wizard screen waits (panel dumps)
void wizard_message(TFT_eSPI &tft, const char *title, const char *text);
// The second drive's disk list: false on Cancel, else *name (or "" for Eject).
bool wizard_disk_picker(TFT_eSPI &tft, bool full, String *name);
#define WIZARD_BLUETOOTH "\x01bluetooth"  // the picker's Bluetooth button (the -bt build)
void wizard_bluetooth(TFT_eSPI &tft);  // pair and forget Bluetooth keyboards and mice
