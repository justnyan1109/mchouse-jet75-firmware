#ifndef _OTA_H_
#define _OTA_H_

#include <stdint.h>

#define OTA_MAX_CHUNK       56u
#define OTA_STATUS_OK       0u
#define OTA_STATUS_FLASH    3u      /* flash erase/program/verify failure */
#define OTA_STATUS_ARGS     4u      /* bad size/offset/order/no active session */
#define OTA_STATUS_CRC      5u      /* staged image CRC mismatch */

/* 0x65 OTA_BEGIN: start a staged raw-code upload (size 1..BOARD_OTA_STAGE_MAX,
 * CRC32 of the raw image bytes as zlib crc32). Returns status; fills capability. */
int ota_begin( uint32_t size, uint32_t crc, uint32_t *max_size_out, uint8_t *max_chunk_out );

/* 0x66 OTA_DATA: sequential chunk (<= OTA_MAX_CHUNK) at offset == received. */
int ota_data( uint32_t offset, const uint8_t *data, uint8_t len, uint32_t *received_out );

/* 0x67 OTA_FINISH validation step: pad/write the last page, verify every staged page
 * was readable by recomputing CRC32 from flash, check completion. Returns status and
 * page count on success. Does not touch the app flash region. */
int ota_finish_prepare( uint32_t *pages_out );

void ota_abort( void );

/* RAM-resident apply routine (section .ramfunc copied to SRAM at boot): erases/writes
 * BOARD_APP_BASE.. from the staging pages, verifies every byte, clears bit0 of the
 * bootflag page and resets. On any failure leaves the trial flag set and resets into
 * the native Upgrader. Never returns. Called with the trial flag already set to 1. */
void ota_apply_ram( uint32_t total_len ) __attribute__( ( noreturn ) );

#endif /* _OTA_H_ */
