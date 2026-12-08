/* Guest side of the Tiny Mac Classic mailbox (firmware: src/bridge.cpp).
 *
 * Byte registers at 0xF00000. Write the command to +0 and request bytes to
 * +2.., then the request length to +1: that runs the command at once. Read
 * the status (0 = ok) at +0, the reply length at +1, reply bytes at +2..
 * Only byte accesses reach the mailbox.
 */
#ifndef MAILBOX_H
#define MAILBOX_H

#define MB_BASE ((volatile unsigned char *)0xF00000UL)

enum {
    MB_PING = 0x00,        /* -> echo of request byte 0 */
    MB_INFO = 0x01,        /* -> 'T' 'M' version host_seen */
    MB_GET_NOW = 0x50,     /* -> seq playing pos.w dur.w title artist album (Pascal, MacRoman) art_seq */
    MB_GET_WEATHER = 0x51, /* -> seq valid day code temp.w hi.w lo.w place ndays, then code hi.w lo.w per day */
    MB_GET_TIME = 0x52,    /* -> ok secs_since_1904.l (local time) */
    MB_GET_ART = 0x53,     /* <- chunk; -> seq size rowbytes chunks, then up to 240 bytes of a 1-bit BitMap */
    MB_HOST_CMD = 0x58,    /* <- 1 play/pause, 2 next, 3 previous */
    MB_TOUCH_CALIBRATE = 0x60, /* runs the 5-point touch calibration on the panel */
    MB_TOUCH_SET = 0x61,   /* <- mode (0 direct, 1 trackpad), pointer offset px */
    MB_TOUCH_GET = 0x62,   /* -> mode, pointer offset px */
    MB_NET_STATUS = 0x70,  /* -> state (0 off, 1 joining, 2 online), dBm, IPv4 x4, network name (Pascal) */
    MB_NET_SETUP = 0x71,   /* restarts the board into the Wi-Fi wizard */
    MB_NET_FORGET = 0x72   /* forgets the network, then the same */
};
enum { MB_CMD_PLAYPAUSE = 1, MB_CMD_NEXT = 2, MB_CMD_PREV = 3 };

static unsigned char mb_call(unsigned char cmd, unsigned char len, const unsigned char *data)
{
    unsigned char i;
    MB_BASE[0] = cmd;
    for (i = 0; i < len; i++) MB_BASE[2 + i] = data[i];
    MB_BASE[1] = len;
    return MB_BASE[0];
}

static unsigned char mb_byte(short i) { return MB_BASE[2 + i]; }
static unsigned short mb_word(short i) { return ((unsigned short)MB_BASE[2 + i] << 8) | MB_BASE[3 + i]; }

/* True when the firmware answers (a real Mac or another emulator won't). */
static Boolean mb_present(void)
{
    unsigned char probe = 0x5A;
    return mb_call(MB_PING, 1, &probe) == 0 && mb_byte(0) == 0x5A && mb_call(MB_INFO, 0, 0) == 0 &&
           mb_byte(0) == 'T' && mb_byte(1) == 'M';
}

static Boolean mb_host_seen(void) { return mb_call(MB_INFO, 0, 0) == 0 && mb_byte(3); }

#endif
