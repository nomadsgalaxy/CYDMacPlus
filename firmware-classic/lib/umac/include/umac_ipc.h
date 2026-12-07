/* Guest <-> ESP32 mailbox at 0xF00000, implemented by the firmware
 * (src/mailbox.cpp). Byte-wide registers, see docs in README.md. */
#ifndef UMAC_IPC_H
#define UMAC_IPC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint8_t umac_ipc_read(uint8_t offset);
void umac_ipc_write(uint8_t offset, uint8_t value);
#ifdef __cplusplus
}
#endif
#endif
