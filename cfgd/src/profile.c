#include "profile.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str( char *dst, size_t sz, const char *src )
{
    if( !dst || sz == 0 ) return;
    if( !src )
    {
        dst[ 0 ] = '\0';
        return;
    }
    snprintf( dst, sz, "%s", src );
}

int profile_load( const char *path, profile_t *pf, char *err, size_t err_sz )
{
    memset( pf, 0, sizeof( *pf ) );
    size_t len = 0;
    pf->raw = read_file( path, &len );
    if( !pf->raw )
    {
        snprintf( err, err_sz, "cannot read profile '%s'", path );
        return -1;
    }
    pf->root = json_parse( pf->raw );
    if( !pf->root )
    {
        snprintf( err, err_sz, "invalid JSON in profile '%s'", path );
        profile_free( pf );
        return -1;
    }
    const jval_t *root = pf->root;
    copy_str( pf->id, sizeof( pf->id ), j_str( j_get( root, "id" ), "unknown" ) );
    copy_str( pf->name, sizeof( pf->name ), j_str( j_get( root, "name" ), pf->id ) );
    copy_str( pf->description, sizeof( pf->description ), j_str( j_get( root, "description" ), "" ) );

    const jval_t *tr = j_get( root, "transport" );
    if( !tr )
    {
        snprintf( err, err_sz, "profile '%s': missing 'transport'", path );
        profile_free( pf );
        return -1;
    }
    const char *ttype = j_str( j_get( tr, "type" ), "hid" );
    if( strcmp( ttype, "hid" ) != 0 )
    {
        snprintf( err, err_sz, "profile '%s': unsupported transport '%s'", path, ttype );
        profile_free( pf );
        return -1;
    }
    pf->vid = (uint16_t)j_u32( j_get( tr, "vid" ), 0 );
    pf->pid = (uint16_t)j_u32( j_get( tr, "pid" ), 0 );
    pf->usage_page = (uint16_t)j_u32( j_get( tr, "usage_page" ), 0 );
    pf->report_size = (int)j_u32( j_get( tr, "report_size" ), 64 );
    if( pf->vid == 0 || pf->pid == 0 || pf->report_size < 8 || pf->report_size > 512 )
    {
        snprintf( err, err_sz, "profile '%s': bad transport vid/pid/report_size", path );
        profile_free( pf );
        return -1;
    }

    const jval_t *pr = j_get( root, "protocol" );
    copy_str( pf->proto_kind, sizeof( pf->proto_kind ), j_str( j_get( pr, "kind" ), "cfgd-v1" ) );
    if( strcmp( pf->proto_kind, "cfgd-v1" ) != 0 )
    {
        snprintf( err, err_sz, "profile '%s': unsupported protocol kind '%s'", path, pf->proto_kind );
        profile_free( pf );
        return -1;
    }
    const jval_t *cmds = j_get( pr, "commands" );
    pf->cmd_get_info = (uint8_t)j_u32( j_get( cmds, "get_info" ), 0x01 );
    pf->cmd_ping = (uint8_t)j_u32( j_get( cmds, "ping" ), 0x02 );
    pf->cmd_read = (uint8_t)j_u32( j_get( cmds, "read" ), 0x10 );
    pf->cmd_reboot = (uint8_t)j_u32( j_get( cmds, "reboot" ), 0xFD );
    pf->cmd_enter_boot = (uint8_t)j_u32( j_get( cmds, "enter_boot" ), 0xFE );
    pf->cmd_get_sensor = (uint8_t)j_u32( j_get( cmds, "get_sensor" ), 0x20 );
    pf->cmd_get_raw = (uint8_t)j_u32( j_get( cmds, "get_raw" ), 0x21 );
    pf->cmd_get_depth = (uint8_t)j_u32( j_get( cmds, "get_depth" ), 0x23 );
    pf->cmd_get_base = (uint8_t)j_u32( j_get( cmds, "get_base" ), 0x24 );
    pf->cmd_get_keycfg = (uint8_t)j_u32( j_get( cmds, "get_keycfg" ), 0x30 );
    pf->cmd_set_keycfg = (uint8_t)j_u32( j_get( cmds, "set_keycfg" ), 0x31 );
    pf->cmd_get_keymap = (uint8_t)j_u32( j_get( cmds, "get_keymap" ), 0x32 );
    pf->cmd_set_keymap = (uint8_t)j_u32( j_get( cmds, "set_keymap" ), 0x33 );
    pf->cmd_save = (uint8_t)j_u32( j_get( cmds, "save" ), 0x35 );
    pf->cmd_reset = (uint8_t)j_u32( j_get( cmds, "reset" ), 0x36 );
    pf->cmd_recalibrate = (uint8_t)j_u32( j_get( cmds, "recalibrate" ), 0x37 );
    pf->cmd_keystate = (uint8_t)j_u32( j_get( cmds, "keystate" ), 0x38 );
    pf->cmd_get_mode = (uint8_t)j_u32( j_get( cmds, "get_mode" ), 0x39 );
    pf->cmd_set_mode = (uint8_t)j_u32( j_get( cmds, "set_mode" ), 0x3A );
    pf->cmd_get_lighting = (uint8_t)j_u32( j_get( cmds, "get_lighting" ), 0x40 );
    pf->cmd_set_lighting = (uint8_t)j_u32( j_get( cmds, "set_lighting" ), 0x41 );
    pf->cmd_set_light_flags = (uint8_t)j_u32( j_get( cmds, "set_light_flags" ), 0x49 );
    pf->cmd_get_perkey = (uint8_t)j_u32( j_get( cmds, "get_perkey" ), 0x42 );
    pf->cmd_set_perkey = (uint8_t)j_u32( j_get( cmds, "set_perkey" ), 0x43 );
    pf->cmd_get_trigger = (uint8_t)j_u32( j_get( cmds, "get_trigger" ), 0x44 );
    pf->cmd_set_trigger = (uint8_t)j_u32( j_get( cmds, "set_trigger" ), 0x45 );
    pf->cmd_fullcal_start = (uint8_t)j_u32( j_get( cmds, "fullcal_start" ), 0x46 );
    pf->cmd_fullcal_finish = (uint8_t)j_u32( j_get( cmds, "fullcal_finish" ), 0x47 );
    pf->cmd_get_fullcal = (uint8_t)j_u32( j_get( cmds, "get_fullcal" ), 0x48 );
    pf->cmd_live_set = (uint8_t)j_u32( j_get( cmds, "live_set" ), 0x50 );
    pf->cmd_get_adv = (uint8_t)j_u32( j_get( cmds, "get_adv" ), 0x54 );
    pf->cmd_set_adv = (uint8_t)j_u32( j_get( cmds, "set_adv" ), 0x55 );
    pf->cmd_get_adv2 = (uint8_t)j_u32( j_get( cmds, "get_adv2" ), 0x4A );
    pf->cmd_set_adv2 = (uint8_t)j_u32( j_get( cmds, "set_adv2" ), 0x4B );
    pf->cmd_get_combo = (uint8_t)j_u32( j_get( cmds, "get_combo" ), 0x4C );
    pf->cmd_set_combo = (uint8_t)j_u32( j_get( cmds, "set_combo" ), 0x4D );
    pf->cmd_get_key_curve = (uint8_t)j_u32( j_get( cmds, "get_key_curve" ), 0x4E );
    pf->cmd_set_key_curve = (uint8_t)j_u32( j_get( cmds, "set_key_curve" ), 0x4F );
    pf->cmd_get_axes = (uint8_t)j_u32( j_get( cmds, "get_axes" ), 0x51 );
    pf->cmd_set_axis = (uint8_t)j_u32( j_get( cmds, "set_axis" ), 0x52 );
    pf->cmd_save_axes = (uint8_t)j_u32( j_get( cmds, "save_axes" ), 0x53 );
    pf->cmd_inject_kbd = (uint8_t)j_u32( j_get( cmds, "inject_kbd" ), 0x60 );
    pf->cmd_inject_consumer = (uint8_t)j_u32( j_get( cmds, "inject_consumer" ), 0x61 );
    pf->cmd_inject_mouse = (uint8_t)j_u32( j_get( cmds, "inject_mouse" ), 0x62 );
    pf->cmd_macro_get_chunk = (uint8_t)j_u32( j_get( cmds, "macro_get_chunk" ), 0x56 );
    pf->cmd_macro_set_chunk = (uint8_t)j_u32( j_get( cmds, "macro_set_chunk" ), 0x57 );
    pf->cmd_macro_save = (uint8_t)j_u32( j_get( cmds, "macro_save" ), 0x58 );
    pf->cmd_macro_play = (uint8_t)j_u32( j_get( cmds, "macro_play" ), 0x59 );
    pf->cmd_macro_stop = (uint8_t)j_u32( j_get( cmds, "macro_stop" ), 0x5A );
    pf->cmd_macro_caps = (uint8_t)j_u32( j_get( cmds, "macro_caps" ), 0x5B );
    pf->cmd_get_profile = (uint8_t)j_u32( j_get( cmds, "get_profile" ), 0x5C );
    pf->cmd_profile_switch = (uint8_t)j_u32( j_get( cmds, "profile_switch" ), 0x5D );
    pf->cmd_profile_store = (uint8_t)j_u32( j_get( cmds, "profile_store" ), 0x5E );
    pf->cmd_profile_rename = (uint8_t)j_u32( j_get( cmds, "profile_rename" ), 0x5F );
    pf->cmd_profile_clear = (uint8_t)j_u32( j_get( cmds, "profile_clear" ), 0x63 );
    pf->cmd_write_flash_page = (uint8_t)j_u32( j_get( cmds, "write_flash_page" ), 0x64 );
    pf->cmd_ota_begin = (uint8_t)j_u32( j_get( cmds, "ota_begin" ), 0x65 );
    pf->cmd_ota_data = (uint8_t)j_u32( j_get( cmds, "ota_data" ), 0x66 );
    pf->cmd_ota_finish = (uint8_t)j_u32( j_get( cmds, "ota_finish" ), 0x67 );
    pf->cmd_get_usb_poll = (uint8_t)j_u32( j_get( cmds, "get_usb_poll" ), 0x68 );
    pf->cmd_set_usb_poll = (uint8_t)j_u32( j_get( cmds, "set_usb_poll" ), 0x69 );
    pf->read_max = (int)j_u32( j_get( pr, "read_max" ), (uint32_t)( pf->report_size - 16 ) );
    pf->ping_max = (int)j_u32( j_get( pr, "ping_max" ), (uint32_t)( pf->report_size - 8 ) );
    if( pf->read_max < 1 || pf->read_max > pf->report_size - 2 ) pf->read_max = pf->report_size - 2;
    if( pf->ping_max < 1 || pf->ping_max > pf->report_size - 2 ) pf->ping_max = pf->report_size - 2;

    const jval_t *rel = j_get( root, "related" );
    const jval_t *up = j_get( rel, "upgrader" );
    pf->upgrader_vid = (uint16_t)j_u32( j_get( up, "vid" ), pf->vid );
    pf->upgrader_pid = (uint16_t)j_u32( j_get( up, "pid" ), 0 );
    copy_str( pf->upgrader_name, sizeof( pf->upgrader_name ), j_str( j_get( up, "name" ), "Upgrader" ) );
    const jval_t *st = j_get( rel, "stock" );
    pf->stock_vid = (uint16_t)j_u32( j_get( st, "vid" ), pf->vid );
    pf->stock_pid = (uint16_t)j_u32( j_get( st, "pid" ), 0 );
    copy_str( pf->stock_name, sizeof( pf->stock_name ), j_str( j_get( st, "name" ), "Stock firmware" ) );
    return 0;
}

void profile_free( profile_t *pf )
{
    if( !pf ) return;
    free( pf->raw );
    json_free( pf->root );
    memset( pf, 0, sizeof( *pf ) );
}
