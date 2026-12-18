/* Generic internal-flash page erase/program helpers (CH32V30x FPEC, 256-byte pages). */
#ifndef _FLASHRW_H_
#define _FLASHRW_H_

#include <stdint.h>

/* Unlock FPEC if locked, turn HSI on, wait idle. Returns 0 on success. */
int  flashrw_prepare( void );
/* Restore FPEC lock bits, clear EOP. */
void flashrw_finish( void );
/* Erase one page (addr rounded down to page size). 0 on success. */
int  flashrw_erase_page( uint32_t addr );
/* Program one page from a RAM buffer (page size bytes). 0 on success. */
int  flashrw_prog_page( uint32_t addr, const void *buf );
/* Erase all pages covering [addr, addr+len) and program data; len should be page aligned.
 * Returns 0 on success. */
int  flashrw_write( uint32_t addr, const void *data, uint32_t len );

#endif /* _FLASHRW_H_ */
