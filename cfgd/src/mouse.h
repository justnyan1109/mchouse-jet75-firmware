/* cfgd - MCHOSE A7 Ultra mouse (Realtek "ryMouse", VID 0x5253) configuration driver.
 *
 * The mouse is a second, independent HID device (not part of the keyboard firmware).
 * All access is plain vendor HID feature reports; no firmware flashing is done here.
 */
#ifndef CFGD_MOUSE_H
#define CFGD_MOUSE_H

#include <stdint.h>
#include <stddef.h>

#define MOUSE_VID 0x5253
#define MOUSE_PID_WIRED   0x0011
#define MOUSE_PID_DONGLE8 0x1020
#define MOUSE_PID_DONGLE1 0x1021
#define MOUSE_STAGES 6

typedef struct
{
    uint8_t profile;            /* active onboard profile 0..2 */
    uint8_t usb_rate_index;     /* polling rate index (0x67 byte 1 high nibble) */
    uint8_t usb_dpi_index;      /* (byte 1 low nibble) */
    uint8_t g_rate_index;       /* 2.4G rate index (byte 2 high nibble) */
    uint8_t g_dpi_index;        /* (byte 2 low nibble) */
    uint8_t active_dpi_index;   /* byte 3 */
    uint16_t dpi[ MOUSE_STAGES ];
    uint8_t dpi_count;          /* 1..6 */
    uint8_t sensor_raw;
    uint8_t lod_index;          /* 0=0.7mm, 1=1mm, 2=2mm */
    uint8_t ripple;
    uint8_t angle_snap;
    uint8_t motion_sync;
    uint8_t game_mode;          /* 1=performance, 2=gaming, 3=extreme */
    uint8_t debounce;           /* ms */
    uint8_t sleep_min;          /* minutes, 0 = disabled */
    struct { uint8_t index, type; uint32_t value; } buttons[ 6 ];
    int8_t rotate_val;
    uint8_t val;
    uint16_t dpi_y[ MOUSE_STAGES ];
    uint8_t raw[ 63 ];
} mouse_cfg_t;

typedef struct
{
    int present;
    uint16_t pid;
    char kind[ 12 ];            /* wired / dongle8k / dongle1k */
    char version[ 32 ];
    int has_devinfo;
    int battery;                /* 0..100, -1 unknown */
    int charging;
    int connect_mode;
    mouse_cfg_t cfg;
    char profile_names[ 3 ][ 64 ];
    char macro_names[ 6 ][ 64 ];   /* names of onboard macros (type 4 buttons) */
} mouse_info_t;

/* Onboard macro events (wire format: 4 bytes per event, see mouse.c) */
typedef struct
{
    uint8_t kind;   /* 0 = mouse button, 1 = key, 2 = delay, 3 = wheel */
    uint8_t down;   /* mouse/key: 1 = press, 0 = release */
    uint16_t arg;   /* mask / HID usage / ms / +-1 */
} mouse_macro_ev_t;

#define MOUSE_MACRO_MAX_EV 255
#define MOUSE_MEV_MOUSE 0
#define MOUSE_MEV_KEY   1
#define MOUSE_MEV_DELAY 2
#define MOUSE_MEV_WHEEL 3
#define MOUSE_BTN_L 1
#define MOUSE_BTN_R 2
#define MOUSE_BTN_M 4
#define MOUSE_BTN_BACK 8
#define MOUSE_BTN_FWD 16

/* Fills *out; returns 0 when a responsive mouse was found, -1 otherwise. */
int mouse_get_info( mouse_info_t *out );

int mouse_set_dpi( int stage, int count, const uint16_t dpi[ MOUSE_STAGES ], const uint16_t dpi_y[ MOUSE_STAGES ] );
int mouse_set_rate( int index );
int mouse_set_flags( int lod_index, int ripple, int angle_snap, int motion_sync, int game_mode );
int mouse_set_debounce( int ms );
int mouse_set_sleep( int minutes );
int mouse_set_button( int index, int type, uint32_t value );
int mouse_switch_profile( int slot );
int mouse_rename_profile( int slot, const char *name );

/* Write an onboard macro for a physical button (0..5), name it and optionally assign
 * the button to it (type 4 = macro). trigger: 0 hold-loop, 1 toggle-loop, 2 once,
 * 3 loop until any other key. Returns 0 on success, -1 bad args, -2 no mouse,
 * -4 read-back verification failed. */
int mouse_set_macro( int button, const char *name, int trigger,
                     const mouse_macro_ev_t *ev, int nev, int assign );
int mouse_get_macro_name( int button, char *out, size_t out_sz );

#endif /* CFGD_MOUSE_H */
