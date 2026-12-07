// Panel ID + RAM probe for the ESP32-2432S028R (CYD). Prints, never draws.
#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

static const int TFT_SCLK = 14, TFT_MISO = 12, TFT_MOSI = 13, TFT_CS = 15, TFT_DC = 2, TFT_BL = 21;
static SPIClass bus(HSPI);

// Sends one command byte, then clocks in n bytes with DC high. The first bit
// after a read command is a dummy clock on ST7789/ILI9341, so we print the
// raw 32-bit word and the word shifted left by one.
static uint32_t read_reg(uint8_t cmd, int n)
{
    bus.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(TFT_CS, LOW);
    digitalWrite(TFT_DC, LOW);
    bus.transfer(cmd);
    digitalWrite(TFT_DC, HIGH);
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | bus.transfer(0);
    digitalWrite(TFT_CS, HIGH);
    bus.endTransaction();
    return v;
}

static void write_cmd(uint8_t cmd)
{
    bus.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(TFT_CS, LOW);
    digitalWrite(TFT_DC, LOW);
    bus.transfer(cmd);
    digitalWrite(TFT_CS, HIGH);
    bus.endTransaction();
}

static void heap(const char *label)
{
    struct { const char *name; uint32_t caps; } caps[] = {
        {"8BIT", MALLOC_CAP_8BIT},
        {"INTERNAL", MALLOC_CAP_INTERNAL},
        {"INTERNAL|8BIT", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT},
        {"DMA", MALLOC_CAP_DMA},
        {"32BIT", MALLOC_CAP_32BIT},
        {"32BIT-only(IRAM)", MALLOC_CAP_32BIT | MALLOC_CAP_EXEC},
    };
    Serial.printf("[ram] --- %s ---\n", label);
    for (auto &c : caps)
        Serial.printf("[ram] %-18s free %7u largest %7u\n", c.name, (unsigned)heap_caps_get_free_size(c.caps),
                      (unsigned)heap_caps_get_largest_free_block(c.caps));
    heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
}

void setup()
{
    Serial.begin(115200);
    delay(500);
    pinMode(TFT_CS, OUTPUT);
    pinMode(TFT_DC, OUTPUT);
    digitalWrite(TFT_CS, HIGH);
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, LOW);
    bus.begin(TFT_SCLK, TFT_MISO, TFT_MOSI, -1);

    write_cmd(0x01);  // SWRESET
    delay(150);
    write_cmd(0x11);  // SLPOUT
    delay(150);
    for (int pass = 0; pass < 2; pass++) {
        uint32_t id = read_reg(0x04, 4);
        Serial.printf("[panel] RDDID 0x04 raw %08x  <<1 %08x\n", (unsigned)id, (unsigned)(id << 1));
        for (uint8_t r : {0xDA, 0xDB, 0xDC}) {
            uint32_t v = read_reg(r, 2);
            Serial.printf("[panel] RDID 0x%02X raw %04x  <<1 %04x\n", r, (unsigned)v, (unsigned)((v << 1) & 0xffff));
        }
        uint32_t d3 = read_reg(0xD3, 4);
        Serial.printf("[panel] ID4 0xD3 raw %08x\n", (unsigned)d3);
        uint32_t st = read_reg(0x09, 5);
        Serial.printf("[panel] RDDST 0x09 raw %010x\n", (unsigned)st);
    }

    heap("boot, Wi-Fi off");
    WiFi.mode(WIFI_STA);
    delay(2000);
    heap("Wi-Fi STA started (not connected)");
    WiFi.mode(WIFI_OFF);
    delay(500);
    heap("Wi-Fi off again");
    Serial.println("[probe] done");
}

void loop() { delay(1000); }
