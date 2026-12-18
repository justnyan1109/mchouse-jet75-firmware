/* macros.h - persistent keyboard macros (per-slot definitions + runtime player).
 *
 * Storage: 8 slots, each a packed macro_def_t (276 bytes):
 *   [count u8][pad 3][name 16][32 steps x 8 bytes]
 * stored in a CRC32-protected blob at BOARD_MACROS_FLASH_ADDR (separate from the
 * settings blob; see board.h).  Keymap action type 0x60 binds a key to a slot:
 *   action[0]=0x60, action[1]=slot 0..7, action[2]=mode:
 *     MACRO_MODE_HOLD (0)   - loop while the key is held
 *     MACRO_MODE_TOGGLE (1) - press starts/stops the loop
 *     MACRO_MODE_ONCE (2)   - play one pass per press
 *
 * Steps are 8 bytes, little-endian fields:
 *   KEY      op=1: flags bit0=1 press / 0 release; a=HID usage 0..127; b=mods
 *   DELAY    op=2: ms = a | (b << 8)
 *   CONSUMER op=3: flags bit0=1 press/0 release; usage = a | (b << 8)
 *   SYSTEM   op=4: flags bit0=1 press/0 release; usage = a | (b << 8)
 *   MOUSE    op=5: flags bit0=set buttons (a & 0x1F), bit1=move x,y, bit2=wheel
 *   END      op=0: stops/loops the macro early
 */
#ifndef MACROS_H
#define MACROS_H

#include <stdint.h>

#define MACROS_SLOTS        8u
#define MACROS_MAX_STEPS    32u
#define MACROS_NAME_LEN     16u

#define MACRO_OP_END        0u
#define MACRO_OP_KEY        1u
#define MACRO_OP_DELAY      2u
#define MACRO_OP_CONSUMER   3u
#define MACRO_OP_SYSTEM     4u
#define MACRO_OP_MOUSE      5u

#define MACRO_MODE_HOLD     0u
#define MACRO_MODE_TOGGLE   1u
#define MACRO_MODE_ONCE     2u

typedef struct
{
    uint8_t op;
    uint8_t flags;
    uint8_t a;
    uint8_t b;
    int8_t  x;
    int8_t  y;
    int8_t  wheel;
    int8_t  aux;
} __attribute__((packed)) macro_step_t;

typedef struct
{
    uint8_t count;
    uint8_t pad[ 3 ];
    char name[ MACROS_NAME_LEN ];
    macro_step_t steps[ MACROS_MAX_STEPS ];
} __attribute__((packed)) macro_def_t;

#define MACRO_DEF_SIZE  ( (int)sizeof( macro_def_t ) )

/* Load persistent macro blob from flash (invalid/erased flash -> empty slots). */
void macros_init( void );

/* Raw slot bytes for chunked host read/write (MACRO_DEF_SIZE bytes per slot). */
const uint8_t *macros_slot_raw( uint8_t slot );
/* Write a chunk into the RAM macro slot (no flash write; call macros_save()).
 * Returns 0 on success, -1 on bad args. */
int  macros_chunk_write( uint8_t slot, uint16_t offset, const uint8_t *data, uint16_t len );
int  macros_validate_all( void );
int  macros_save( void );                            /* validate + write blob + verify */
int  macros_loaded_ok( void );

/* Playback controls (called by the key engine for 0x60 keymap actions, and by
 * the protocol preview command). */
void macros_hold( uint8_t slot, int down );
void macros_toggle( uint8_t slot );
void macros_once( uint8_t slot );
void macros_stop_all( void );
void macros_tick( uint32_t now_ms );
int  macros_running( uint8_t slot );

/* Merge currently active macro outputs into keyboard accumulators. */
void macros_merge_kbd( uint8_t *mods, uint8_t bitmap[ 16 ], uint16_t *consumer, uint16_t *system );

/* Current macro mouse buttons (OR of active slots) + pending relative motion
 * (consumed by the key engine report builder). */
void macros_get_mouse( uint8_t *buttons, int32_t *dx, int32_t *dy, int32_t *wheel );

#endif /* MACROS_H */
