#ifndef _BOOTFLAG_H_
#define _BOOTFLAG_H_

#include "board.h"

/* Native bootloader enters Upgrader on next reset when bit0 of byte0 of the boot-flag page is 1,
 * and jumps to the app at BOARD_APP_BASE when 0. */
#define BOOTFLAG_PAGE_ADDR   BOARD_BOOTFLAG_PAGE
#define BOOTFLAG_PAGE_WORDS  ( BOARD_FLASH_PAGE_SIZE / 4u )

int  bootflag_get( void );
int  bootflag_write_bit0( int set );      /* RMW of the flash page, returns 0 on ok */
void pfic_system_reset( void );           /* WCH software reset via PFIC_CFGR=0xBEEF0080 */

#endif /* _BOOTFLAG_H_ */
