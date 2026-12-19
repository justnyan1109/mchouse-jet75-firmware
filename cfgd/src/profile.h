/* cfgd - device profile (JSON) loader: transport, protocol command codes, related PIDs */
#ifndef CFGD_PROFILE_H
#define CFGD_PROFILE_H

#include <stddef.h>
#include <stdint.h>
#include "json.h"

typedef struct
{
    char *raw;                 /* source JSON text (kept for /api/profile) */
    jval_t *root;

    char id[ 64 ];
    char name[ 160 ];
    char description[ 256 ];

    /* transport */
    uint16_t vid;
    uint16_t pid;
    uint16_t usage_page;
    int report_size;

    /* protocol */
    char proto_kind[ 32 ];
    uint8_t cmd_get_info;
    uint8_t cmd_ping;
    uint8_t cmd_read;
    uint8_t cmd_reboot;
    uint8_t cmd_enter_boot;
    uint8_t cmd_get_sensor;
    uint8_t cmd_get_raw;
    uint8_t cmd_get_depth;
    uint8_t cmd_get_base;
    uint8_t cmd_get_keycfg;
    uint8_t cmd_set_keycfg;
    uint8_t cmd_get_keymap;
    uint8_t cmd_set_keymap;
    uint8_t cmd_save;
    uint8_t cmd_reset;
    uint8_t cmd_recalibrate;
    uint8_t cmd_keystate;
    uint8_t cmd_get_mode;
    uint8_t cmd_set_mode;
    uint8_t cmd_get_lighting;
    uint8_t cmd_set_lighting;
    uint8_t cmd_set_light_flags;
    uint8_t cmd_get_perkey;
    uint8_t cmd_set_perkey;
    uint8_t cmd_get_trigger;
    uint8_t cmd_set_trigger;
    uint8_t cmd_fullcal_start;
    uint8_t cmd_fullcal_finish;
    uint8_t cmd_get_fullcal;
    uint8_t cmd_live_set;
    uint8_t cmd_get_adv;
    uint8_t cmd_set_adv;
    uint8_t cmd_get_adv2;
    uint8_t cmd_set_adv2;
    uint8_t cmd_get_combo;
    uint8_t cmd_set_combo;
    uint8_t cmd_get_key_curve;
    uint8_t cmd_set_key_curve;
    uint8_t cmd_get_axes;
    uint8_t cmd_set_axis;
    uint8_t cmd_save_axes;
    uint8_t cmd_inject_kbd;
    uint8_t cmd_inject_consumer;
    uint8_t cmd_inject_mouse;
    uint8_t cmd_macro_get_chunk;
    uint8_t cmd_macro_set_chunk;
    uint8_t cmd_macro_save;
    uint8_t cmd_macro_play;
    uint8_t cmd_macro_stop;
    uint8_t cmd_macro_caps;
    uint8_t cmd_get_profile;
    uint8_t cmd_profile_switch;
    uint8_t cmd_profile_store;
    uint8_t cmd_profile_rename;
    uint8_t cmd_profile_clear;
    uint8_t cmd_write_flash_page;
    uint8_t cmd_ota_begin;
    uint8_t cmd_ota_data;
    uint8_t cmd_ota_finish;
    uint8_t cmd_get_usb_poll;
    uint8_t cmd_set_usb_poll;
    int read_max;
    int ping_max;

    /* related device states (optional) */
    uint16_t upgrader_vid, upgrader_pid;
    char upgrader_name[ 128 ];
    uint16_t stock_vid, stock_pid;
    char stock_name[ 128 ];
} profile_t;

/* Loads and validates a profile. Returns 0 on success. */
int profile_load( const char *path, profile_t *pf, char *err, size_t err_sz );
void profile_free( profile_t *pf );

#endif /* CFGD_PROFILE_H */
