// Wi-Fi: settings, the station-mode link (NTP, weather, the Tiny Mac app over
// the LAN) and the switches into the setup wizard. See net.cpp.
#pragma once
#include <Arduino.h>

enum NetState { NET_OFF, NET_CONNECTING, NET_ONLINE };

struct NetConfig {
    String ssid, pass, place;
    float lat = NAN, lon = NAN;
    bool fahrenheit = true;
    int32_t utc_offset = 0;  // the last one Open-Meteo reported for the place
};
extern NetConfig cfg;

void net_load_config();
bool net_wants_setup(bool boot_held);  // call once at power-up
static const int NET_SAVED = 5;  // networks remembered, newest first
int net_saved(String *ssids, String *passes);  // passes may be nullptr
void net_save_wifi(const char *ssid, const char *pass);  // adds it (or updates it) as the newest
void net_forget_ssid(const char *ssid);
String net_best_saved(String *pass);  // the strongest saved network in range (scans if more than one)
void net_save_place(const char *place, float lat, float lon, bool fahrenheit);
void net_request_setup();  // restarts into the wizard
void net_forget();         // forgets every network, restarts into the wizard
void net_begin();          // normal boot: join the saved network
void net_poll();           // core 0, often
NetState net_state();
void net_status(char *ssid, size_t n, uint32_t *ip, int *rssi);
bool net_client_connected();
void net_send_line(const char *json);
void net_forget_tokens();  // clears every LAN pairing
