// Settings: one table of keys shared by tinymac.cfg, NVS and the serial/LAN
// config messages. Precedence: tinymac.cfg (microSD, then the LittleFS
// partition) over NVS, over the on-screen wizard. See config.cpp for the keys.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

bool config_check(const char *key, const char *value); // would config_set accept it?
bool config_set(const char *key, const char *value);  // validates, stores in NVS; false if rejected
String config_get(const char *key);                   // "" if unset (the password always reads "")
bool config_read_file();                              // applies tinymac.cfg; true if it named a network
void config_to_json(JsonObject out);                  // every key; the password only as "wifi_pass_set"
