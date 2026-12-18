/* Lighting engine for Jet75-II custom firmware.
 * Effects (settings_light_effect):
 *   0 static per-key colours (settings_light_perkey)
 *   1 reactive: base colour -> active colour smoothly by Hall depth (ease-out)
 *   2 rainbow wave across physical X/Y, pressed keys flash toward white
 *   3 breathing between colour1 and colour2, pressed keys brighten
 *   4 horizontal gradient colour1 -> colour2, pressed keys brighten
 *   5 off (black)
 *   6 typing trail: pressed keys glow colour2/white, released keys decay back to colour1
 * Status indicator overlay (settings_light_flags): bit0 lights Caps Lock keys when the host
 * Caps LED is on; bit1 lights Fn keys while a Fn layer is active (held or one-shot).
 * Master brightness 0..100 scales all channels. Rendering is throttled to ~30 fps and
 * only changed LEDs mark the LED transport dirty, so static/off effects cost no I2C traffic.
 * While the host bus is suspended (PC sleep/hibernate/shutdown with standby power) the
 * engine stops rendering and pushes one all-black frame so the backlight turns off without
 * any host daemon; on resume the current effect is re-sent in full. */
#include <string.h>
#include "api/api.h"
#include "board.h"
#include "settings.h"
#include "keys.h"
#include "hid.h"
#include "leds.h"
#include "lighting.h"

#define LIGHT_KEYS 80u
#define LIGHT_EFFECTS SETTINGS_LIGHT_EFFECTS

static uint8_t  last_px[ 82 ][ 3 ];
static uint8_t  trail[ LIGHT_KEYS ];            /* effect 6 per-key decay level 0..255 */
static uint32_t anim_ms;
static uint32_t last_now_ms;
static uint32_t last_render_ms;
static uint8_t  time_started;

static uint8_t  change_gen;
static uint8_t  seen_gen;
static uint8_t  saved_gen;
static uint32_t change_ms;
static uint8_t  last_brightness;
static uint8_t  usb_off;                       /* host suspended -> black frame pushed */

/* host live colours (Lua scripts / screen sync): RAM buffer, overrides effect for 1 s after last chunk */
static uint8_t  live_buf[ LIGHT_KEYS ][ 3 ];
static uint8_t  live_active;
static uint32_t live_last_ms;

void lighting_live_set( uint8_t first, uint8_t count, const uint8_t *rgb )
{
    uint8_t i;
    if( first >= LIGHT_KEYS || count == 0 || (uint16_t)first + count > LIGHT_KEYS ) return;
    for( i = 0; i < count; i++ )
    {
        live_buf[ first + i ][ 0 ] = rgb[ 3u * i ];
        live_buf[ first + i ][ 1 ] = rgb[ 3u * i + 1u ];
        live_buf[ first + i ][ 2 ] = rgb[ 3u * i + 2u ];
    }
    live_active = 1;
    live_last_ms = last_now_ms;
}

int lighting_live_active( void )
{
    return live_active ? 1 : 0;
}

/* colour presets cycled by Fn colour keys (c1 = base, c2 = active) */
typedef struct { uint8_t c1[ 3 ]; uint8_t c2[ 3 ]; } light_preset_t;
static const light_preset_t light_presets[ ] = {
    { { 14, 12, 40 }, { 0, 220, 255 } },       /* indigo -> cyan (default) */
    { { 30, 8, 40 },  { 255, 90, 40 } },       /* sunset */
    { { 8, 24, 20 },  { 60, 255, 60 } },       /* neon green */
    { { 24, 10, 48 }, { 200, 120, 255 } },     /* lavender */
    { { 30, 18, 4 },  { 255, 200, 60 } },      /* gold */
    { { 10, 24, 44 }, { 200, 240, 255 } },     /* ice */
    { { 36, 8, 28 },  { 255, 80, 150 } },      /* rose */
};
#define LIGHT_PRESET_COUNT ( (int)( sizeof( light_presets ) / sizeof( light_presets[ 0 ] ) ) )

static uint8_t scale_bright( uint8_t v, uint8_t bright )
{
    return (uint8_t)( ( (uint32_t)v * bright + 50u ) / 100u );
}

/* mix a->b, k 0..1600 */
static uint8_t mix_ch( uint8_t a, uint8_t b, uint32_t k )
{
    return (uint8_t)( ( (uint32_t)a * ( 1600u - k ) + (uint32_t)b * k + 800u ) / 1600u );
}

/* ease-out 0..1600 from depth 0..1600 (fast rise, smooth saturation) */
static uint32_t depth_curve( uint32_t d )
{
    uint32_t e;
    if( d > 1600u ) d = 1600u;
    e = 1600u - d;
    return 1600u - ( e * e ) / 1600u;
}

static void hue_to_rgb( uint8_t hue, uint8_t *r, uint8_t *g, uint8_t *b )
{
    uint8_t region = hue / 43u;
    uint8_t rem = (uint8_t)( ( hue - region * 43u ) * 6u );
    uint8_t q = (uint8_t)( 255u - rem );
    switch( region )
    {
        case 0: *r = 255; *g = rem; *b = 0; break;
        case 1: *r = q;   *g = 255; *b = 0; break;
        case 2: *r = 0;   *g = 255; *b = rem; break;
        case 3: *r = 0;   *g = q;   *b = 255; break;
        case 4: *r = rem; *g = 0;   *b = 255; break;
        default: *r = 255; *g = 0;  *b = q; break;
    }
}

/* Status overlay: override the colour of indicator keys (Caps Lock / Fn keys). */
static int status_override( uint8_t m, uint8_t *r, uint8_t *g, uint8_t *b )
{
    uint8_t flags = settings_light_flags;
    uint8_t base;
    const uint8_t *a;
    if( flags == 0u || m >= LIGHT_KEYS || settings_light_effect == 5u ) return 0;
    base = keys_ui_base_layer( );
    if( base >= SETTINGS_LAYERS ) base = 0;
    a = settings_keymap[ base ][ m ];
    if( ( flags & 0x01u ) && ( hid_kbd_leds & 0x02u ) &&
        a[ 0 ] == 0x10 && a[ 1 ] == 0 && a[ 2 ] == 0x39 )
    {
        *r = 255; *g = 255; *b = 255;            /* Caps Lock key lit while Caps is on */
        return 1;
    }
    if( ( flags & 0x02u ) && keys_ui_layer( ) != base && a[ 0 ] == 0xF0 && a[ 1 ] == 0xFF )
    {
        *r = 255; *g = 255; *b = 255;            /* Fn key lit while Fn/one-shot layer is active */
        return 1;
    }
    return 0;
}

static void emit( uint8_t m, uint8_t r, uint8_t g, uint8_t b, uint8_t bright )
{
    (void)status_override( m, &r, &g, &b );
    r = scale_bright( r, bright );
    g = scale_bright( g, bright );
    b = scale_bright( b, bright );
    if( last_px[ m ][ 0 ] == r && last_px[ m ][ 1 ] == g && last_px[ m ][ 2 ] == b )
    {
        return;
    }
    last_px[ m ][ 0 ] = r;
    last_px[ m ][ 1 ] = g;
    last_px[ m ][ 2 ] = b;
    leds_set( m, r, g, b );
}

static void render_effect( void )
{
    const uint8_t eff = settings_light_effect;
    const uint8_t bright = settings_light_brightness;
    const uint8_t *c1 = settings_light_c1;
    const uint8_t *c2 = settings_light_c2;
    uint32_t sp = settings_light_speed;
    int m;

    if( live_active )
    {
        for( m = 0; m < (int)LIGHT_KEYS; m++ )
        {
            emit( (uint8_t)m, live_buf[ m ][ 0 ], live_buf[ m ][ 1 ], live_buf[ m ][ 2 ], bright );
        }
        emit( 80, 0, 0, 0, 100 );
        emit( 81, 0, 0, 0, 100 );
        return;
    }

    if( eff == 5u || bright == 0u )
    {
        for( m = 0; m < 82; m++ )
        {
            emit( (uint8_t)m, 0, 0, 0, 100 );
        }
        return;
    }

    if( eff == 0u )
    {
        /* static per-key colours */
        for( m = 0; m < (int)LIGHT_KEYS; m++ )
        {
            emit( (uint8_t)m, settings_light_perkey[ m ][ 0 ], settings_light_perkey[ m ][ 1 ],
                  settings_light_perkey[ m ][ 2 ], bright );
        }
        emit( 80, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        emit( 81, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        return;
    }

    if( eff == 1u )
    {
        /* reactive: base -> active by depth */
        for( m = 0; m < (int)LIGHT_KEYS; m++ )
        {
            uint32_t k = depth_curve( keys_get_depth_matrix( m ) );
            uint8_t r = mix_ch( c1[ 0 ], c2[ 0 ], k );
            uint8_t g = mix_ch( c1[ 1 ], c2[ 1 ], k );
            uint8_t b = mix_ch( c1[ 2 ], c2[ 2 ], k );
            emit( (uint8_t)m, r, g, b, bright );
        }
        emit( 80, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        emit( 81, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        return;
    }

    if( eff == 2u )
    {
        /* rainbow wave across physical coordinates */
        uint32_t phase = ( anim_ms * ( sp + 20u ) ) / 800u;
        for( m = 0; m < 82; m++ )
        {
            uint32_t hue = ( (uint32_t)leds_x( (uint8_t)m ) * 3u ) / 4u +
                           ( (uint32_t)leds_y( (uint8_t)m ) / 4u ) + phase;
            uint8_t r, g, b;
            hue_to_rgb( (uint8_t)( hue & 0xFFu ), &r, &g, &b );
            if( m < (int)LIGHT_KEYS )
            {
                uint32_t k = depth_curve( keys_get_depth_matrix( m ) );
                k = ( k * 3u ) / 4u;             /* pressed key washes toward white */
                r = mix_ch( r, 255, k );
                g = mix_ch( g, 255, k );
                b = mix_ch( b, 255, k );
            }
            emit( (uint8_t)m, r, g, b, bright );
        }
        return;
    }

    if( eff == 3u )
    {
        /* breathing between colour1 and colour2 */
        uint32_t period = 6000u - sp * 48u;   /* 6 s .. 1.2 s */
        uint32_t p = ( anim_ms % period ) * 1600u / period;
        uint32_t k = ( p < 800u ) ? ( p * 2u ) : ( ( 1600u - p ) * 2u );
        uint8_t cr = mix_ch( c1[ 0 ], c2[ 0 ], k );
        uint8_t cg = mix_ch( c1[ 1 ], c2[ 1 ], k );
        uint8_t cb = mix_ch( c1[ 2 ], c2[ 2 ], k );
        for( m = 0; m < (int)LIGHT_KEYS; m++ )
        {
            uint32_t dk = depth_curve( keys_get_depth_matrix( m ) );
            dk = dk / 3u;
            emit( (uint8_t)m, mix_ch( cr, 255, dk ), mix_ch( cg, 255, dk ), mix_ch( cb, 255, dk ), bright );
        }
        emit( 80, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        emit( 81, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
        return;
    }

    if( eff == 6u )
    {
        /* typing trail: held keys stay lit, released keys fade back to colour1 */
        for( m = 0; m < (int)LIGHT_KEYS; m++ )
        {
            uint32_t d = keys_get_depth_matrix( (uint8_t)m );
            uint8_t lv = trail[ m ];
            if( d > 80u )
            {
                uint32_t rel = d > 1600u ? 1600u : d;
                uint32_t nl = 200u + ( rel * 55u ) / 1600u;
                if( nl > lv ) lv = (uint8_t)nl;
            }
            else if( lv != 0u )
            {
                uint32_t dec = (uint32_t)lv - ( (uint32_t)lv >> 3 ) - 1u;
                lv = ( dec >= 2u ) ? (uint8_t)dec : 0u;
            }
            trail[ m ] = lv;
            {
                uint32_t k = ( (uint32_t)lv * (uint32_t)lv * 1600u ) / 65025u;
                uint8_t r = mix_ch( c1[ 0 ], c2[ 0 ], k );
                uint8_t g = mix_ch( c1[ 1 ], c2[ 1 ], k );
                uint8_t b = mix_ch( c1[ 2 ], c2[ 2 ], k );
                if( d > 80u )
                {
                    uint32_t wk = depth_curve( d );
                    wk = ( wk * 3u ) / 4u;
                    r = mix_ch( r, 255, wk );
                    g = mix_ch( g, 255, wk );
                    b = mix_ch( b, 255, wk );
                }
                emit( (uint8_t)m, r, g, b, bright );
            }
        }
        emit( 80, c2[ 0 ] / 2, c2[ 1 ] / 2, c2[ 2 ] / 2, bright );
        emit( 81, c2[ 0 ] / 2, c2[ 1 ] / 2, c2[ 2 ] / 2, bright );
        return;
    }

    /* eff == 4: horizontal gradient colour1 -> colour2, pressed keys brighten */
    for( m = 0; m < (int)LIGHT_KEYS; m++ )
    {
        uint32_t xk = ( (uint32_t)leds_x( (uint8_t)m ) * 1600u ) / 255u;
        uint8_t r = mix_ch( c1[ 0 ], c2[ 0 ], xk );
        uint8_t g = mix_ch( c1[ 1 ], c2[ 1 ], xk );
        uint8_t b = mix_ch( c1[ 2 ], c2[ 2 ], xk );
        uint32_t dk = depth_curve( keys_get_depth_matrix( m ) );
        dk = ( dk * 2u ) / 3u;               /* wash toward white on press */
        emit( (uint8_t)m, mix_ch( r, 255, dk ), mix_ch( g, 255, dk ), mix_ch( b, 255, dk ), bright );
    }
    emit( 80, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
    emit( 81, c1[ 0 ] / 2, c1[ 1 ] / 2, c1[ 2 ] / 2, bright );
}

void lighting_init( void )
{
    memset( last_px, 0xFF, sizeof( last_px ) );
    memset( trail, 0, sizeof( trail ) );
    anim_ms = 0;
    last_now_ms = 0;
    last_render_ms = 0;
    time_started = 0;
    change_gen = 0;
    seen_gen = 0;
    saved_gen = 0;
    change_ms = 0;
    last_brightness = settings_light_brightness ? settings_light_brightness : 80;
    usb_off = 0;
}

void lighting_notify_changed( void )
{
    change_gen++;
}

void lighting_invalidate( void )
{
    /* settings were replaced (profile switch): re-send every LED on the next render */
    memset( last_px, 0xFF, sizeof( last_px ) );
    memset( trail, 0, sizeof( trail ) );
    live_active = 0;
}

int lighting_save_pending( void )
{
    return change_gen != saved_gen;
}

void lighting_tick( uint32_t now_ms )
{
    uint32_t dt;
    int susp;

    if( !time_started )
    {
        time_started = 1;
        last_now_ms = now_ms;
        last_render_ms = now_ms;
        change_ms = now_ms;
    }
    dt = now_ms - last_now_ms;
    last_now_ms = now_ms;
    if( dt > 100u ) dt = 100u;
    susp = api_usb_suspended( );
    if( !susp ) anim_ms += dt;              /* freeze animation phase while the host sleeps */

    if( live_active && ( now_ms - live_last_ms ) > 1000u )
    {
        live_active = 0;                    /* host stopped sending live frames -> back to built-in effect */
    }

    /* deferred save: 500 ms after last change and no keys held */
    if( change_gen != saved_gen )
    {
        if( change_gen != seen_gen )
        {
            seen_gen = change_gen;
            change_ms = now_ms;
        }
        else if( ( now_ms - change_ms ) >= 500u && !keys_any_down( ) )
        {
            if( settings_save( ) == 0 )
            {
                saved_gen = change_gen;
            }
            else
            {
                change_ms = now_ms;          /* retry later */
            }
        }
    }

    /* USB suspend = PC sleep/hibernate/shutdown while +5V standby keeps the MCU alive:
     * stop rendering and push one all-black frame. On resume mark every LED dirty so the
     * active effect/indicator overlay is redrawn (the LED controllers keep their config). */
    if( susp )
    {
        if( !usb_off )
        {
            usb_off = 1;
            leds_off( );
        }
        return;
    }
    if( usb_off )
    {
        usb_off = 0;
        lighting_invalidate( );
    }

    if( ( now_ms - last_render_ms ) < 25u)
    {
        return;
    }
    if( leds_busy( ) )
    {
        return;
    }
    last_render_ms = now_ms;
    render_effect( );
}

void lighting_effect_step( int dir )
{
    int e = (int)settings_light_effect;
    if( e == 5 ) e = ( dir > 0 ) ? -1 : 7;
    do
    {
        e += dir;
        if( e < 0 ) e = 6;
        else if( e > 6 ) e = 0;
    } while( e == 5 );
    settings_light_effect = (uint8_t)e;
    lighting_notify_changed( );
}

void lighting_effect_off( void )
{
    settings_light_effect = 5;
    lighting_notify_changed( );
}

void lighting_brightness_step( int delta )
{
    int b = (int)settings_light_brightness + delta;
    if( b < 0 ) b = 0;
    if( b > 100 ) b = 100;
    if( b != 0 ) last_brightness = (uint8_t)b;
    settings_light_brightness = (uint8_t)b;
    lighting_notify_changed( );
}

void lighting_brightness_toggle( void )
{
    if( settings_light_brightness != 0u )
    {
        last_brightness = settings_light_brightness;
        settings_light_brightness = 0;
    }
    else
    {
        settings_light_brightness = last_brightness ? last_brightness : 80;
    }
    lighting_notify_changed( );
}

void lighting_speed_step( int delta )
{
    int s = (int)settings_light_speed + delta;
    if( s < 0 ) s = 0;
    if( s > 100 ) s = 100;
    settings_light_speed = (uint8_t)s;
    lighting_notify_changed( );
}

void lighting_color_preset_step( int dir )
{
    int idx = 0, i;
    /* find current preset by matching colour2, else start from 0 */
    for( i = 0; i < LIGHT_PRESET_COUNT; i++ )
    {
        if( memcmp( settings_light_c2, light_presets[ i ].c2, 3 ) == 0 &&
            memcmp( settings_light_c1, light_presets[ i ].c1, 3 ) == 0 )
        {
            idx = i;
            break;
        }
    }
    idx = ( idx + dir ) % LIGHT_PRESET_COUNT;
    if( idx < 0 ) idx += LIGHT_PRESET_COUNT;
    memcpy( settings_light_c1, light_presets[ idx ].c1, 3 );
    memcpy( settings_light_c2, light_presets[ idx ].c2, 3 );
    lighting_notify_changed( );
}
