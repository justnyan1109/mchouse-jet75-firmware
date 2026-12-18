/* api_flash.h - internal flash erase/program/write helpers (CH32V30x FPEC).
 *
 * NOTE: the native bootloader may leave FPEC unlocked (LOCK=0 and/or FLOCK=0).
 * Writing the unlock key sequence to an already-unlocked FPEC raises a bus error
 * on CH32V30x, so keys are written only when the corresponding lock bit is set.
 */
#ifndef API_FLASH_H
#define API_FLASH_H

#include <stdint.h>

int  api_flash_prepare( void );
void api_flash_finish( void );
int  api_flash_erase_page( uint32_t addr );
int  api_flash_prog_page( uint32_t addr, const void *buf );

/* Page-rounded write with interrupts masked (erase + program, 0xFF padding). */
int  api_flash_write( uint32_t addr, const void *data, uint32_t len );

#endif /* API_FLASH_H */
