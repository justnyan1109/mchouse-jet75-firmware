/* api_irq.h - critical-section helpers for WCH QingKe (CH32V30x).
 *
 * These access machine CSRs (mstatus), so the core must run in M-mode. The WCH startup
 * template value 0x6088 leaves MPP=00 -> mret drops to U-mode, where machine CSR access
 * traps as illegal instruction; startup_ch32v30x.S sets MPP=11 (mstatus = 0x7888) instead.
 */
#ifndef API_IRQ_H
#define API_IRQ_H

#include <stdint.h>

#define MSTATUS_MIE (1u << 3)

/* Disable maskable interrupts, return previous mstatus to pass to irq_restore(). */
static inline uint32_t irq_save( void )
{
    uint32_t mstatus;
    uint32_t mie = MSTATUS_MIE;
    __asm__ volatile ( "csrr %0, mstatus" : "=r"(mstatus) );
    __asm__ volatile ( "csrc mstatus, %0" :: "r"(mie) );
    return mstatus;
}

/* Restore mstatus saved by irq_save(). */
static inline void irq_restore( uint32_t mstatus )
{
    __asm__ volatile ( "csrw mstatus, %0" :: "r"(mstatus) );
}

static inline void irq_disable( void )
{
    uint32_t mie = MSTATUS_MIE;
    __asm__ volatile ( "csrc mstatus, %0" :: "r"(mie) );
}

#endif /* API_IRQ_H */
