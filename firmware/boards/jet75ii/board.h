/* Board profile: MCHOSE Jet75-II (CH32V307, 80-key Hall keyboard)
 *
 * Single place for board-specific constants. Add a new board by creating
 * boards/<name>/{board.h,Link.ld} and building with BOARD=<name>.
 * mkimage.py parses the BOARD_* numeric macros below from this file.
 */
#ifndef BOARD_H
#define BOARD_H

/* ---- identity (custom firmware uses its own PID so stock tools ignore it) ---- */
#define BOARD_NAME                  "jet75ii"
#define BOARD_USB_VID               0x41E4
#define BOARD_USB_PID               0x211C      /* custom fw; stock app = 0x211A, Upgrader = 0x211B */
#define BOARD_USB_BCD_DEVICE        0x0100
#define BOARD_USB_MANUFACTURER      "MCHOSE"
#define BOARD_USB_PRODUCT           "Jet75-Custom"
#define BOARD_USB_SERIAL            "jl75fw01"
#define BOARD_USB_HID_USAGE_PAGE    0xFF00
#define BOARD_USB_HID_USAGE         1
#define BOARD_USB_HID_REPORT_SIZE   64

/* ---- flash layout (byte addresses) ---- */
#define BOARD_FLASH_BASE            0x08000000UL
#define BOARD_FLASH_SIZE            0x00040000UL    /* 256 KiB */
#define BOARD_FLASH_PAGE_SIZE       256UL
#define BOARD_APP_BASE              0x08005000UL    /* stock bootloader owns 0x0-0x4FFF */
#define BOARD_IMAGE_CODE_MAX        0x1B100UL       /* max code+data bytes from app base */
#define BOARD_IMAGE_INFO_PAGE       0x08020000UL    /* app info page (VID/PID/version/date) */
#define BOARD_IMAGE_INFO_LEN        0x100UL
#define BOARD_BOOTFLAG_PAGE         0x08020100UL    /* bootloader checks byte0 bit0 (1 -> Upgrader) */
#define BOARD_BOOTFLAG_BYTE         0x50            /* flag chunk byte0 in image = bit0 0 -> boot app */
#define BOARD_IMAGE_FLAG_CHUNK_LEN  0x20UL
#define BOARD_IMAGE_LEN             ( ( BOARD_BOOTFLAG_PAGE - BOARD_APP_BASE ) + BOARD_IMAGE_FLAG_CHUNK_LEN )

/* ---- RAM ---- */
#define BOARD_RAM_BASE              0x20000000UL
#define BOARD_RAM_SIZE              0x8000UL        /* 32 KiB SRAM configuration */

/* ---- boot recovery combo: hold Esc (scan 50) + Backspace (scan 44) at power-on ----
 * Both keys must read at least BOARD_RECOVERY_RAW_MARGIN below the mean raw value of all
 * 80 keys for BOARD_RECOVERY_SCANS consecutive scans during initial calibration; the app
 * then sets the trial flag and resets into the native Upgrader (0x41E4:0x211B). */
#define BOARD_RECOVERY_KEY_A         50u      /* Esc */
#define BOARD_RECOVERY_KEY_B         44u      /* Backspace */
#define BOARD_RECOVERY_RAW_MARGIN    300u     /* filtered ADC counts below 80-key mean */
#define BOARD_RECOVERY_SCANS         16u      /* consecutive scans (~28 ms at ~577 scans/s) */

/* ---- trial boot / fail-safe timing ---- */
#define BOARD_IWDG_PRESCALER        4u              /* SDK IWDG_Prescaler_64 (LSI 40 kHz / 64) */
#define BOARD_IWDG_RELOAD           1250u           /* ~2.0 s */
#define BOARD_LOOP_MS               5u
#define BOARD_CONFIRM_ENUM_MS       1000u           /* enumerated for this long before clearing trial flag */
#define BOARD_CONFIRM_DEADLINE_MS   3000u           /* max time from boot to USB enumerated */

/* ---- Hall sensor matrix (stock hardware topology) ----
 * 80 keys = 8 mux banks (PC0..PC2) x 5 ranks x 2 ADCs (dual regular simultaneous).
 * ADC1 ranks 1..5: channels 14,0,4,6,3  (PC4,PA0,PA4,PA6,PA3)
 * ADC2 ranks 1..5: channels 7,1,15,2,8  (PA7,PA1,PC5,PA2,PB0)
 * DMA1_Channel1 copies 5 x u32 words from ADC1->RDATAR per bank; word = {ADC1 low16, ADC2 high16}.
 * Key index in the 80-key map: 2*(bank*5 + rank0) + half (0 = ADC1/low, 1 = ADC2/high).
 */
#define BOARD_HALL_KEYS             80u
#define BOARD_HALL_BANKS            8u
#define BOARD_HALL_RANKS            5u
#define BOARD_HALL_AIN_GPIOA_MASK   0x00FFu     /* PA0..PA7 analog */
#define BOARD_HALL_AIN_GPIOC_MASK   0x0030u     /* PC4,PC5 analog */
#define BOARD_HALL_AIN_GPIOB_MASK   0x0001u     /* PB0 analog */
#define BOARD_HALL_BANK_GPIO_BASE   0x40011000UL /* GPIOC */
#define BOARD_HALL_BANK_MASK        0x0007u     /* PC0..PC2 = bank 0..7 */
/* extra GPIO outputs enabled by the stock init (bit masks + initial levels) */
#define BOARD_GPIO_OUT_A_MASK       0x7800u     /* PA11..PA14 output */
#define BOARD_GPIO_OUT_A_HIGH       0x1800u     /* PA11,PA12 high; PA13,PA14 low */
#define BOARD_GPIO_OUT_A_FAST       0x6000u     /* PA13,PA14 50 MHz, others 2 MHz */
#define BOARD_GPIO_OUT_C_MASK       0x000Fu     /* PC0..PC3 output */
#define BOARD_GPIO_OUT_C_HIGH       0x0000u

/* ---- own persistent settings region (thresholds + keymap + lighting + RT + advanced keys; 16 pages) ---- */
#define BOARD_SETTINGS_FLASH_ADDR   0x08028000UL
#define BOARD_SETTINGS_FLASH_LEN    0x1000UL
/* ---- persistent keyboard macros blob (separate from settings; 8 slots x 276 B) ---- */
#define BOARD_MACROS_FLASH_ADDR     0x0802A000UL
#define BOARD_MACROS_FLASH_LEN      0x1000UL
/* ---- profile slots: slot 0 = settings blob above, slots 1..7 in free flash; macros are shared ---- */
#define BOARD_PROFILE_COUNT         8u
#define BOARD_PROFILE_META_ADDR     0x0802B000UL   /* 1 page metadata: active slot + names + CRC */
#define BOARD_PROFILE_META_LEN      0x100UL
#define BOARD_PROFILE_SLOTS_ADDR    0x0802C000UL   /* slot 1..7, each BOARD_SETTINGS_FLASH_LEN */
#define BOARD_PROFILE_NAME_LEN      16u
/* ---- virtual analog axes config blob (shared across profiles) ---- */
#define BOARD_AXES_FLASH_ADDR       0x08033000UL
#define BOARD_AXES_FLASH_LEN        0x100UL        /* one flash page, blob uses 44 B */

/* ---- self-OTA staging: free flash pages outside app/data/bootloader areas ----
 * Stage A = 0x08034000..0x0803FDFF (190 pages; the last two pages of the
 *           256 KiB window at 0x0803FE00..0x0803FFFF must never be written:
 *           writing them breaks bootloader boot on hardware, verified)
 * Stage B = 0x0802B100..0x0802BFFF (15 pages after profile metadata page)
 * Stage C = 0x08033100..0x08033FFF (15 pages after virtual axes page)
 * Total 220 pages = 56,320 bytes. OTA_FINISH validates the staged CRC32 and then
 * ota_apply_ram() (RAM-resident, .ramfunc) copies/verifies raw code to BOARD_APP_BASE,
 * clears bootflag bit0 and resets; any failure leaves the trial flag set so the device
 * falls back to the native Upgrader (0x41E4:0x211B). */
#define BOARD_OTA_STAGE_A_ADDR      0x08034000UL
#define BOARD_OTA_STAGE_A_PAGES     190u
#define BOARD_OTA_STAGE_B_ADDR      0x0802B100UL
#define BOARD_OTA_STAGE_B_PAGES     15u
#define BOARD_OTA_STAGE_C_ADDR      0x08033100UL
#define BOARD_OTA_STAGE_C_PAGES     15u
#define BOARD_OTA_STAGE_PAGES       220u
#define BOARD_OTA_STAGE_MAX         56320UL

/* ---- key engine defaults (stock trigger defaults: press 0x1a0, release 0x95, range 0x73a) ---- */
#define BOARD_KEY_CAL_SCANS         128u            /* scans averaged for rest baseline at boot */
#define BOARD_KEY_RANGE_DEFAULT     1850u           /* depth = delta * 1024 / range, clamp 1600 */
#define BOARD_KEY_ACT_DEFAULT       416u            /* depth units (1600 = full 4 mm travel) */
#define BOARD_KEY_REL_DEFAULT       149u

/* ---- protocol limits ---- */
#define BOARD_PROTO_READ_MAX        48u
#define BOARD_PROTO_SENSOR_MAX      24u
#define BOARD_PROTO_INFO_PREFIX     "jet75-fw 0.2 " /* + build date/time + " bf=<0|1>" */

#endif /* BOARD_H */
