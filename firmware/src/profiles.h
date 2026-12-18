/* Profile slots: 8 independent settings profiles (thresholds, keymap, lighting, RT, advanced
 * keys, combos). Slot 0 is the legacy settings blob at BOARD_SETTINGS_FLASH_ADDR; slots 1..7
 * live in free flash at BOARD_PROFILE_SLOTS_ADDR (each BOARD_SETTINGS_FLASH_LEN bytes).
 * The active slot and 16-byte per-slot names are stored in one CRC-protected metadata page at
 * BOARD_PROFILE_META_ADDR. Macros remain shared (separate blob). */
#ifndef _PROFILES_H_
#define _PROFILES_H_

#include <stdint.h>
#include "board.h"

#define PROFILES_COUNT      BOARD_PROFILE_COUNT
#define PROFILES_NAME_LEN   BOARD_PROFILE_NAME_LEN

void     profiles_init( void );
uint8_t  profiles_active_slot( void );
uint32_t profiles_slot_addr( uint8_t slot );      /* 0 if slot out of range */

/* Request a switch from a keymap action (0x70): applied by profiles_tick() once all keys are up. */
void     profiles_request_switch( uint8_t slot );
void     profiles_tick( void );

/* Direct operations (cfgd / protocol). Return 0 on success, negative error:
 *  -1 bad slot, -2 empty/invalid slot blob or flash write error, -3 meta write error,
 *  -4 reload failed. */
int profiles_switch( uint8_t slot );
int profiles_store( uint8_t slot );               /* snapshot current RAM settings into slot */
int profiles_clear( uint8_t slot );               /* invalidate non-active slot */
int profiles_rename( uint8_t slot, const uint8_t name[ PROFILES_NAME_LEN ] );
int profiles_info( uint8_t slot, uint8_t *active, uint8_t *valid, uint8_t name[ PROFILES_NAME_LEN ] );

#endif /* _PROFILES_H_ */
