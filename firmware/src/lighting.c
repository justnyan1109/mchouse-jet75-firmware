/* Lighting engine for Jet75-II custom firmware.
 * Effects (settings_light_effect):
 *   0 static per-key colours (settings_light_perkey)
 *   1 reactive: base colour -> active colour smoothly by Hall depth (ease-out)
 *   2 rainbow wave across physical X/Y, pressed keys flash toward white
 *   3 breathing between colour1 and colour2, pressed keys brighten
 *   4 horizontal gradient colour1 -> colour2, pressed keys brighten
 *   5 off (black)
 *   6 typing trail: pressed keys glow colour2/white, released keys decay back to colour1
 *   7 aurora: two interfering diagonal sine waves flowing between colour1 and colour2
 *   8 ripple: concentric waves radiating from the centre with white crests
 * Status/layout flags (settings_light_flags): bit0 lights Caps Lock keys when the host Caps
 * LED is on; bit1 lights Fn keys while a Fn layer is active (held or one-shot); bit2 enables
 * a short slot-coloured flash overriding the effect on profile switch.
 * Master brightness 0..100 scales all channels. Rendering is throttled to ~30 fps and
 * only changed LEDs mark the LED transport dirty, so static/off effects cost no I2C traffic.
 * While the host bus is suspended (PC sleep/hibernate/shutdown with standby power) the
 * engine stops rendering and pushes one all-black frame so the backlight turns off without
 * any host daemon; on resume the current effect is re-sent in full. */
#include <string.h>
#include "api/api.h"
#include "api/api_time.h"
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

static uint32_t change_gen;
static uint32_t seen_gen;
static uint32_t saved_gen;
static uint32_t change_ms;
static uint32_t save_hold_until;
static uint8_t  last_brightness;
static uint8_t  usb_off;                       /* host suspended -> black frame pushed */
#define LIGHT_PROFILE_FLASH_MS 320u
static uint32_t flash_until_ms;
static uint8_t  flash_slot;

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

/* Standard colour palette (primary/secondary colour keys, previews). */
static const uint8_t light_palette[ ][ 3 ] = {
    { 255,  48,  48 },     /* red */
    { 255, 128,   0 },     /* orange */
    { 255, 214,   0 },     /* yellow */
    { 170, 255,  48 },     /* lime */
    {  48, 224,  96 },     /* green */
    {   0, 224, 184 },     /* teal */
    {   0, 196, 255 },     /* sky blue */
    {  64, 112, 255 },     /* blue */
    { 120,  72, 255 },     /* indigo */
    { 184,  80, 255 },     /* violet */
    { 236,  64, 220 },     /* magenta */
    { 255,  88, 168 },     /* pink */
};
#define LIGHT_PALETTE_COUNT ( (int)( sizeof( light_palette ) / sizeof( light_palette[ 0 ] ) ) )

static int palette_nearest( const uint8_t c[ 3 ] )
{
    int i, best = 0;
    int32_t bestd = 0x7FFFFFFF;
    for( i = 0; i < LIGHT_PALETTE_COUNT; i++ )
    {
        int32_t dr = (int32_t)c[ 0 ] - (int32_t)light_palette[ i ][ 0 ];
        int32_t dg = (int32_t)c[ 1 ] - (int32_t)light_palette[ i ][ 1 ];
        int32_t db = (int32_t)c[ 2 ] - (int32_t)light_palette[ i ][ 2 ];
        int32_t d = dr * dr + dg * dg + db * db;
        if( d < bestd ) { bestd = d; best = i; }
    }
    return best;
}

static void palette_step( uint8_t c[ 3 ], int dir )
{
    int idx = palette_nearest( c );
    idx = ( idx + dir ) % LIGHT_PALETTE_COUNT;
    if( idx < 0 ) idx += LIGHT_PALETTE_COUNT;
    memcpy( c, light_palette[ idx ], 3 );
}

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

/* Smooth integer sine approximation: phase 0..255 -> -128..128 (parabola per half-wave). */
static int32_t sin_q8( uint8_t x )
{
    uint32_t t = ( x & 0x80u ) ? (uint32_t)( 256u - x ) : (uint32_t)x;
    int32_t y = (int32_t)( ( 4u * t * ( 128u - t ) ) / 128u );
    return ( x & 0x80u ) ? -y : y;
}

/* Map a -128..128 wave value to a colour mix 0..1600 around center with amplitude. */
static uint32_t wave_to_k( int32_t w, int32_t center, int32_t amp )
{
    int32_t v = center + ( w * amp ) / 128;
    if( v < 0 ) v = 0;
    if( v > 1600 ) v = 1600;
    return (uint32_t)v;
}

static void emit( uint8_t m, uint8_t r, uint8_t g, uint8_t b, uint8_t bright );

/* Fn-layer shortcut overlay: while an Fn layer is held (and the Fn indicator flag is set),
 * the normal effect/live frame is replaced by only the keys that have an action on the current
 * layer. Primary colour keys use c1, secondary colour keys c2, brightness/speed keys are lit
 * according to the current brightness/speed values; all other LEDs are off. */
/* (anim_ms * mult) / div without 32-bit overflow or 64-bit libgcc division. */
static uint32_t anim_phase( uint32_t mult, uint32_t div )
{
    return ( anim_ms / div ) * mult + ( ( anim_ms % div ) * mult ) / div;
}

static int fn_overlay_active( void )
{
    uint8_t layer, base;
    if( ( settings_light_flags & SETTINGS_LIGHT_FLAG_FN ) == 0u ) return 0;
    layer = keys_ui_layer( );
    base = keys_ui_base_layer( );
    return ( layer != base && layer < (uint8_t)SETTINGS_LAYERS ) ? 1 : 0;
}

static void fn_visible_colour( uint8_t r, uint8_t g, uint8_t b, uint8_t *ro, uint8_t *go, uint8_t *bo )
{
    uint8_t mx = ( r > g ) ? r : g;
    if( b > mx ) mx = b;
    if( mx == 0u )
    {
        *ro = 130; *go = 140; *bo = 170;
        return;
    }
    if( mx < 110u )
    {
        uint32_t sc = ( 110u * 256u ) / mx;
        r = (uint8_t)( ( (uint32_t)r * sc ) >> 8 );
        g = (uint8_t)( ( (uint32_t)g * sc ) >> 8 );
        b = (uint8_t)( ( (uint32_t)b * sc ) >> 8 );
    }
    *ro = r; *go = g; *bo = b;
}

static void render_fn_overlay( void )
{
    const uint8_t layer = keys_ui_layer( );
    const uint8_t bright = settings_light_brightness;
    const uint8_t out_b = ( bright < 40u ) ? 40u : bright;
    uint8_t c1[ 3 ], c2[ 3 ];
    uint8_t br_v = (uint8_t)( 70u + ( (uint32_t)bright * 185u ) / 100u );
    uint8_t sp_v = (uint8_t)( 70u + ( (uint32_t)settings_light_speed * 185u ) / 100u );
    int m;
    fn_visible_colour( settings_light_c1[ 0 ], settings_light_c1[ 1 ], settings_light_c1[ 2 ], &c1[ 0 ], &c1[ 1 ], &c1[ 2 ] );
    fn_visible_colour( settings_light_c2[ 0 ], settings_light_c2[ 1 ], settings_light_c2[ 2 ], &c2[ 0 ], &c2[ 1 ], &c2[ 2 ] );
    for( m = 0; m < (int)LIGHT_KEYS; m++ )
    {
        const uint8_t *a = settings_keymap[ layer ][ m ];
        uint8_t r = 0, g = 0, b = 0;
        if( a[ 0 ] == 0x10u && a[ 1 ] == 0u && a[ 2 ] == 0u )
        {
            emit( (uint8_t)m, 0, 0, 0, 100 );
            continue;
        }
        if( a[ 0 ] == 0xF0u )
        {
            switch( a[ 1 ] )
            {
                case 0xFF: r = g = b = 255; break;                 /* Fn key itself */
                case 0x40: case 0x41: r = c1[ 0 ]; g = c1[ 1 ]; b = c1[ 2 ]; break;
                case 0x42: case 0x43: r = c2[ 0 ]; g = c2[ 1 ]; b = c2[ 2 ]; break;
                case 0x32: case 0x33: case 0x35: r = g = b = br_v; break;
                case 0x36: case 0x37: r = g = b = sp_v; break;
                default: r = 150; g = 170; b = 210; break;        /* effects/OS/legacy */
            }
        }
        else
        {
            r = 150; g = 170; b = 210;                             /* media/keys/macros/axes */
        }
        emit( (uint8_t)m, r, g, b, out_b );
    }
    emit( 80, 0, 0, 0, 100 );
    emit( 81, 0, 0, 0, 100 );
}

/* Status overlay: override the colour of indicator keys (Caps Lock / Fn keys). */
static int status_override( uint8_t m, uint8_t *r, uint8_t *g, uint8_t *b )
{
    uint8_t flags = settings_light_flags;
    uint8_t base;
    const uint8_t *a;
    if( fn_overlay_active( ) ) return 0;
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

/* Short slotted flash on profile switch (bit2 of settings_light_flags); hue identifies slot. */
static void render_profile_flash( uint32_t now_ms )
{
    uint32_t elapsed;
    uint32_t p;
    uint32_t k;
    uint8_t hue, hr, hg, hb;
    int m;

    if( flash_until_ms == 0u || (int32_t)( flash_until_ms - now_ms ) <= 0 ) return;
    elapsed = LIGHT_PROFILE_FLASH_MS - ( flash_until_ms - now_ms );
    p = ( elapsed * 1600u ) / LIGHT_PROFILE_FLASH_MS;
    k = ( p < 800u ) ? ( p * 2u ) : ( ( 1600u - p ) * 2u );
    hue = (uint8_t)( ( flash_slot & 7u ) * 32u );
    hue_to_rgb( hue, &hr, &hg, &hb );
    for( m = 0; m < 82; m++ )
    {
        uint8_t r = mix_ch( hr, 255u, k );
        uint8_t g = mix_ch( hg, 255u, k );
        uint8_t b = mix_ch( hb, 255u, k );
        uint8_t bb = (uint8_t)( ( (uint32_t)settings_light_brightness * k ) / 1600u );
        emit( (uint8_t)m, r, g, b, bb );
    }
}

static void render_effect( void )
{
    const uint8_t eff = settings_light_effect;
    const uint8_t bright = settings_light_brightness;
    const uint8_t *c1 = settings_light_c1;
    const uint8_t *c2 = settings_light_c2;
    uint32_t sp = settings_light_speed;
    int m;

    if( fn_overlay_active( ) )
    {
        render_fn_overlay( );
        return;
    }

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

    if( flash_until_ms != 0u && (int32_t)( flash_until_ms - last_now_ms ) > 0 )
    {
        render_profile_flash( last_now_ms );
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
        uint32_t phase = anim_phase( sp + 20u, 800u );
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

    if( eff == 7u )
    {
        /* aurora: two interfering diagonal sine waves flowing between c1 and c2 */
        uint32_t phase = anim_phase( sp + 20u, 600u );
        for( m = 0; m < 82; m++ )
        {
            uint8_t x = leds_x( (uint8_t)m );
            uint8_t y = leds_y( (uint8_t)m );
            int32_t w1 = sin_q8( (uint8_t)( ( (uint32_t)x * 3u ) / 4u + phase ) );
            int32_t w2 = sin_q8( (uint8_t)( ( (uint32_t)y * 2u ) / 3u + ( x >> 2 ) - ( phase >> 1 ) ) );
            uint32_t k = wave_to_k( w1 + w2 / 2, 800, 520 );
            uint8_t r = mix_ch( c1[ 0 ], c2[ 0 ], k );
            uint8_t g = mix_ch( c1[ 1 ], c2[ 1 ], k );
            uint8_t b = mix_ch( c1[ 2 ], c2[ 2 ], k );
            if( m < (int)LIGHT_KEYS )
            {
                uint32_t dk = depth_curve( keys_get_depth_matrix( (uint8_t)m ) );
                dk = ( dk * 2u ) / 3u;
                r = mix_ch( r, 255, dk );
                g = mix_ch( g, 255, dk );
                b = mix_ch( b, 255, dk );
            }
            emit( (uint8_t)m, r, g, b, bright );
        }
        return;
    }

    if( eff == 8u )
    {
        /* ripple: concentric waves radiating from the centre with white crests */
        uint32_t phase = anim_phase( sp + 20u, 550u );
        for( m = 0; m < 82; m++ )
        {
            int32_t dx = (int32_t)leds_x( (uint8_t)m ) - 128;
            int32_t dy = (int32_t)leds_y( (uint8_t)m ) - 128;
            uint32_t adx = (uint32_t)( dx < 0 ? -dx : dx );
            uint32_t ady = (uint32_t)( dy < 0 ? -dy : dy );
            uint32_t rdist = adx + ady;
            int32_t w = sin_q8( (uint8_t)( rdist * 2u - phase ) );
            uint32_t k = wave_to_k( w, 800, 640 );
            uint8_t r = mix_ch( c1[ 0 ], c2[ 0 ], k );
            uint8_t g = mix_ch( c1[ 1 ], c2[ 1 ], k );
            uint8_t b = mix_ch( c1[ 2 ], c2[ 2 ], k );
            if( w > 72 )
            {
                uint32_t wh = ( (uint32_t)( w - 72 ) * 1600u ) / 56u;
                if( wh > 1600u ) wh = 1600u;
                r = mix_ch( r, 255, wh );
                g = mix_ch( g, 255, wh );
                b = mix_ch( b, 255, wh );
            }
            if( m < (int)LIGHT_KEYS )
            {
                uint32_t dk = depth_curve( keys_get_depth_matrix( (uint8_t)m ) );
                dk = ( dk * 3u ) / 4u;
                r = mix_ch( r, 255, dk );
                g = mix_ch( g, 255, dk );
                b = mix_ch( b, 255, dk );
            }
            emit( (uint8_t)m, r, g, b, bright );
        }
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
    save_hold_until = 0;
    last_brightness = settings_light_brightness ? settings_light_brightness : 80;
    usb_off = 0;
    flash_until_ms = 0;
    flash_slot = 0;
}

void lighting_profile_flash( uint8_t slot )
{
    if( ( settings_light_flags & SETTINGS_LIGHT_FLAG_PROFILE_FLASH ) == 0u )
    {
        flash_until_ms = 0;
        return;
    }
    flash_slot = slot & 7u;
    flash_until_ms = last_now_ms + LIGHT_PROFILE_FLASH_MS;
}

void lighting_notify_changed( void )
{
    change_gen++;
}

void lighting_ack_saved( void )
{
    saved_gen = change_gen;
    seen_gen = change_gen;
}

void lighting_hold_saves( uint32_t ms )
{
    save_hold_until = api_time_ms( ) + ms;
}

void lighting_flush_pending( void )
{
    if( change_gen != saved_gen )
    {
        if( settings_save( ) == 0 ) lighting_ack_saved( );
    }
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

    /* deferred save: 500 ms after last change and no keys held; paused during restore/OTA */
    if( change_gen != saved_gen )
    {
        if( save_hold_until != 0u && (int32_t)( save_hold_until - now_ms ) > 0 )
        {
            change_ms = now_ms;
        }
        else if( change_gen != seen_gen )
        {
            seen_gen = change_gen;
            change_ms = now_ms;
        }
        else if( ( now_ms - change_ms ) >= 500u && !keys_any_down( ) )
        {
            if( settings_save( ) == 0 )
            {
                lighting_ack_saved( );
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
    if( e == 5 ) e = ( dir > 0 ) ? -1 : 9;
    do
    {
        e += dir;
        if( e < 0 ) e = 8;
        else if( e > 8 ) e = 0;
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

void lighting_color_step( int which, int dir )
{
    uint8_t *c = which ? settings_light_c2 : settings_light_c1;
    palette_step( c, dir );
    lighting_notify_changed( );
}

void lighting_color_preset_step( int dir )
{
    palette_step( settings_light_c1, dir );
    palette_step( settings_light_c2, dir );
    lighting_notify_changed( );
}
