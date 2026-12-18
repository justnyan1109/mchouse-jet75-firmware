/* cdc.c - supplemental USB CDC ACM host channel.
 *
 * Runs over EP6 bulk IN / EP7 bulk OUT (plus EP5 notify endpoint in the descriptor) and
 * carries a compact binary frame protocol:
 *   A5 5A | type u8 | len u16 LE | payload[len] | crc16 LE (CCITT-FALSE over type+len+payload)
 *
 * Host request types (bit7 = 0) are answered by response type (type | 0x80) whose payload
 * starts with a status byte:
 *   0x01 PING          echo payload (<= 64 bytes)          -> 0x81 status + echo
 *   0x02 INFO          -                                   -> 0x82 status + ASCII info
 *   0x03 STATUS        -                                   -> 0x83 status + 36-byte debug struct
 *   0x10 DEPTH         first u8, count u8                  -> 0x90 status + count x u16 depth
 *   0x11 RAW           first u8, count u8                  -> 0x91 status + count x u16 raw ADC
 *   0x12 BASE          first u8, count u8                  -> 0x92 status + count x u16 baseline
 *   0x13 STREAM_DEPTH  hz u16 LE (0 = off)                 -> 0x93 status + actual hz u16 LE
 *   0x14 HOST_FRAME    240 bytes RGB (80 x 3, RAM live)    -> silent (no response)
 * Unsolicited telemetry (bit7 = 1):
 *   0xB0 DEPTH_FRAME   scan u32, time_ms u32, 80 x u16 depth (168-byte payload)
 *
 * The depth stream is pushed at the configured interval and HOST_FRAME feeds lighting.c live
 * colours, letting heavy effects run on the PC at much higher frame rates than HID chunks.
 */
#include <string.h>
#include "api/api.h"
#include "sensor.h"
#include "keys.h"
#include "settings.h"
#include "lighting.h"
#include "cdc.h"

#define CDC_MAGIC0              0xA5u
#define CDC_MAGIC1              0x5Au
#define CDC_HDR_LEN             5u
#define CDC_CRC_LEN             2u
#define CDC_MAX_PAYLOAD         240u
#define CDC_RX_RING_SIZE        512u
#define CDC_TX_RING_SIZE        512u
#define CDC_PING_MAX            64u
#define CDC_STREAM_MAX_HZ       1000u
#define CDC_TELEMETRY_DEPTH_LEN 168u

/* host -> device request types */
#define CDC_REQ_PING            0x01u
#define CDC_REQ_INFO            0x02u
#define CDC_REQ_STATUS          0x03u
#define CDC_REQ_DEPTH           0x10u
#define CDC_REQ_RAW             0x11u
#define CDC_REQ_BASE            0x12u
#define CDC_REQ_STREAM_DEPTH    0x13u
#define CDC_REQ_HOST_FRAME      0x14u

/* unsolicited telemetry frame type */
#define CDC_FRAME_DEPTH         0xB0u

/* response status codes */
#define CDC_ST_OK               0u
#define CDC_ST_BAD_ARGS         1u
#define CDC_ST_UNKNOWN_CMD      2u

static const char cdc_info_str[] = "jet75-cdc 1 keys=80 max_payload=240 build=" __DATE__ " " __TIME__;

/* TX ring: bytes of complete frames queued for EP6 bulk IN. */
static uint8_t  tx_ring[ CDC_TX_RING_SIZE ];
static uint16_t tx_head, tx_tail;
static uint8_t  tx_zlp_needed;

/* RX frame assembly state (streamed from the USB stack RX ring). */
static uint8_t  rx_state, rx_type, rx_len_lo;
static uint16_t rx_len, rx_pos, rx_crc_calc, rx_crc_recv;
static uint8_t  rx_payload[ CDC_MAX_PAYLOAD ];
static uint8_t  resp_buf[ CDC_MAX_PAYLOAD ];
static uint8_t  last_usb_ready;

/* counters exposed in STATUS */
static uint32_t frames_rx;
static uint32_t tx_drops;
static uint32_t crc_errors;
static uint32_t host_frames;

/* depth telemetry stream state */
static uint16_t depth_stream_hz;            /* actual send rate, 0 = off */
static uint16_t depth_stream_interval_ms;
static uint32_t depth_stream_next_ms;

static void put_u16( uint8_t *p, uint16_t v )
{
    p[ 0 ] = (uint8_t)( v & 0xFFu );
    p[ 1 ] = (uint8_t)( v >> 8 );
}

static void put_u32( uint8_t *p, uint32_t v )
{
    p[ 0 ] = (uint8_t)( v & 0xFFu );
    p[ 1 ] = (uint8_t)( ( v >> 8 ) & 0xFFu );
    p[ 2 ] = (uint8_t)( ( v >> 16 ) & 0xFFu );
    p[ 3 ] = (uint8_t)( ( v >> 24 ) & 0xFFu );
}

static uint16_t crc16_update( uint16_t crc, uint8_t b )
{
    int i;
    crc ^= (uint16_t)( (uint16_t)b << 8 );
    for( i = 0; i < 8; i++ )
    {
        if( crc & 0x8000u ) crc = (uint16_t)( ( crc << 1 ) ^ 0x1021u );
        else crc = (uint16_t)( crc << 1 );
    }
    return crc;
}

/* ---- TX ring ---- */
static uint16_t tx_used( void )
{
    return (uint16_t)( ( tx_head - tx_tail ) & ( CDC_TX_RING_SIZE - 1u ) );
}

static void tx_clear( void )
{
    tx_head = 0;
    tx_tail = 0;
    tx_zlp_needed = 0;
}

static void tx_push( uint8_t b )
{
    tx_ring[ tx_head ] = b;
    tx_head = (uint16_t)( ( tx_head + 1u ) & ( CDC_TX_RING_SIZE - 1u ) );
}

int cdc_send_frame( uint8_t type, const uint8_t *payload, uint16_t len )
{
    uint16_t total, used, free_space, crc, i;
    if( len > CDC_MAX_PAYLOAD ) return -1;
    if( !api_usb_cdc_ready( ) ) return -1;
    total = (uint16_t)( CDC_HDR_LEN + len + CDC_CRC_LEN );
    used = tx_used( );
    free_space = (uint16_t)( ( CDC_TX_RING_SIZE - 1u ) - used );
    if( free_space < total )
    {
        tx_drops++;
        return -1;
    }
    crc = 0xFFFFu;
    tx_push( CDC_MAGIC0 );
    tx_push( CDC_MAGIC1 );
    tx_push( type );
    crc = crc16_update( crc, type );
    tx_push( (uint8_t)( len & 0xFFu ) );
    crc = crc16_update( crc, (uint8_t)( len & 0xFFu ) );
    tx_push( (uint8_t)( len >> 8 ) );
    crc = crc16_update( crc, (uint8_t)( len >> 8 ) );
    for( i = 0; i < len; i++ )
    {
        uint8_t b = payload ? payload[ i ] : 0u;
        tx_push( b );
        crc = crc16_update( crc, b );
    }
    tx_push( (uint8_t)( crc & 0xFFu ) );
    tx_push( (uint8_t)( crc >> 8 ) );
    return 0;
}

/* ---- response helpers ---- */
static void respond_data( uint8_t req_type, uint8_t status, const uint8_t *data, uint16_t len )
{
    if( req_type == 0u || ( req_type & 0x80u ) ) return;
    if( len > (uint16_t)( CDC_MAX_PAYLOAD - 1u ) ) len = (uint16_t)( CDC_MAX_PAYLOAD - 1u );
    resp_buf[ 0 ] = status;
    if( len && data ) memcpy( resp_buf + 1, data, len );
    cdc_send_frame( (uint8_t)( req_type | 0x80u ), resp_buf, (uint16_t)( len + 1u ) );
}

static void respond_status( uint8_t req_type, uint8_t status )
{
    resp_buf[ 0 ] = status;
    if( req_type == 0u || ( req_type & 0x80u ) ) return;
    cdc_send_frame( (uint8_t)( req_type | 0x80u ), resp_buf, 1u );
}

static void handle_array_req( uint8_t type, const uint8_t *payload, uint16_t len, uint8_t source )
{
    uint8_t first, count, i;
    uint8_t *out;
    if( len != 2u )
    {
        respond_status( type, CDC_ST_BAD_ARGS );
        return;
    }
    first = payload[ 0 ];
    count = payload[ 1 ];
    if( first >= (uint8_t)SENSOR_KEYS || count == 0u || (uint16_t)first + count > SENSOR_KEYS )
    {
        respond_status( type, CDC_ST_BAD_ARGS );
        return;
    }
    resp_buf[ 0 ] = CDC_ST_OK;
    out = resp_buf + 1;
    for( i = 0; i < count; i++ )
    {
        uint16_t v;
        if( source == 0u ) v = keys_get_depth( (int)first + (int)i );
        else if( source == 1u ) v = (uint16_t)sensor_raw[ (int)first + (int)i ];
        else v = keys_get_base( (int)first + (int)i );
        put_u16( out + 2u * i, v );
    }
    cdc_send_frame( (uint8_t)( type | 0x80u ), resp_buf, (uint16_t)( 1u + 2u * count ) );
}

static void handle_status( uint8_t type, uint32_t now_ms )
{
    uint8_t *p;
    uint32_t flags;
    resp_buf[ 0 ] = CDC_ST_OK;
    p = resp_buf + 1;
    flags = 0;
    if( keys_calibrated( ) ) flags |= 1u;
    if( settings_loaded_ok( ) ) flags |= 2u;
    if( depth_stream_interval_ms != 0u ) flags |= 4u;
    if( lighting_live_active( ) ) flags |= 8u;
    if( api_usb_cdc_ready( ) ) flags |= 16u;
    put_u32( p + 0, flags );
    put_u32( p + 4, (uint32_t)sensor_errors );
    put_u32( p + 8, (uint32_t)sensor_scans );
    put_u32( p + 12, now_ms );
    put_u16( p + 16, depth_stream_hz );
    put_u16( p + 18, 0u );
    put_u32( p + 20, frames_rx );
    put_u32( p + 24, tx_drops );
    put_u32( p + 28, crc_errors );
    put_u32( p + 32, host_frames );
    cdc_send_frame( (uint8_t)( type | 0x80u ), resp_buf, 1u + 36u );
}

static void handle_stream_depth( uint8_t type, const uint8_t *payload, uint16_t len, uint32_t now_ms )
{
    uint16_t hz, interval;
    uint8_t out[ 2 ];
    if( len != 2u )
    {
        respond_status( type, CDC_ST_BAD_ARGS );
        return;
    }
    hz = (uint16_t)( payload[ 0 ] | ( (uint16_t)payload[ 1 ] << 8 ) );
    if( hz == 0u )
    {
        depth_stream_hz = 0u;
        depth_stream_interval_ms = 0u;
    }
    else
    {
        if( hz > CDC_STREAM_MAX_HZ ) hz = CDC_STREAM_MAX_HZ;
        interval = (uint16_t)( ( 1000u + hz - 1u ) / hz );
        if( interval == 0u ) interval = 1u;
        depth_stream_interval_ms = interval;
        depth_stream_hz = (uint16_t)( 1000u / interval );
        depth_stream_next_ms = now_ms + interval;
    }
    put_u16( out, depth_stream_hz );
    respond_data( type, CDC_ST_OK, out, 2u );
}

static void handle_host_frame( const uint8_t *payload, uint16_t len )
{
    if( len != 240u ) return;
    lighting_live_set( 0, 20, payload );
    lighting_live_set( 20, 20, payload + 60 );
    lighting_live_set( 40, 20, payload + 120 );
    lighting_live_set( 60, 20, payload + 180 );
    host_frames++;
}

static void rx_dispatch( uint8_t type, const uint8_t *payload, uint16_t len, uint32_t now_ms )
{
    switch( type )
    {
        case CDC_REQ_PING:
            if( len <= CDC_PING_MAX ) respond_data( type, CDC_ST_OK, payload, len );
            else respond_status( type, CDC_ST_BAD_ARGS );
            break;
        case CDC_REQ_INFO:
            respond_data( type, CDC_ST_OK, (const uint8_t *)cdc_info_str, (uint16_t)strlen( cdc_info_str ) );
            break;
        case CDC_REQ_STATUS:
            handle_status( type, now_ms );
            break;
        case CDC_REQ_DEPTH:
            handle_array_req( type, payload, len, 0u );
            break;
        case CDC_REQ_RAW:
            handle_array_req( type, payload, len, 1u );
            break;
        case CDC_REQ_BASE:
            handle_array_req( type, payload, len, 2u );
            break;
        case CDC_REQ_STREAM_DEPTH:
            handle_stream_depth( type, payload, len, now_ms );
            break;
        case CDC_REQ_HOST_FRAME:
            handle_host_frame( payload, len );
            break;
        default:
            respond_status( type, CDC_ST_UNKNOWN_CMD );
            break;
    }
}

/* ---- RX frame parser ---- */
enum
{
    RX_MAGIC0 = 0,
    RX_MAGIC1,
    RX_TYPE,
    RX_LEN0,
    RX_LEN1,
    RX_PAYLOAD,
    RX_CRC0,
    RX_CRC1
};

static void rx_reset( void )
{
    rx_state = RX_MAGIC0;
    rx_len = 0;
    rx_pos = 0;
}

static void rx_feed( uint8_t b, uint32_t now_ms )
{
    switch( rx_state )
    {
        case RX_MAGIC0:
            if( b == CDC_MAGIC0 ) rx_state = RX_MAGIC1;
            break;
        case RX_MAGIC1:
            if( b == CDC_MAGIC1 ) rx_state = RX_TYPE;
            else if( b == CDC_MAGIC0 ) rx_state = RX_MAGIC1;
            else rx_state = RX_MAGIC0;
            break;
        case RX_TYPE:
            rx_type = b;
            rx_crc_calc = crc16_update( 0xFFFFu, b );
            rx_state = RX_LEN0;
            break;
        case RX_LEN0:
            rx_len_lo = b;
            rx_crc_calc = crc16_update( rx_crc_calc, b );
            rx_state = RX_LEN1;
            break;
        case RX_LEN1:
            rx_len = (uint16_t)( (uint16_t)rx_len_lo | ( (uint16_t)b << 8 ) );
            rx_crc_calc = crc16_update( rx_crc_calc, b );
            if( rx_len > CDC_MAX_PAYLOAD || rx_type == 0u || ( rx_type & 0x80u ) )
            {
                crc_errors++;
                rx_reset( );
            }
            else
            {
                rx_pos = 0;
                rx_state = ( rx_len == 0u ) ? RX_CRC0 : RX_PAYLOAD;
            }
            break;
        case RX_PAYLOAD:
            rx_payload[ rx_pos++ ] = b;
            rx_crc_calc = crc16_update( rx_crc_calc, b );
            if( rx_pos >= rx_len ) rx_state = RX_CRC0;
            break;
        case RX_CRC0:
            rx_crc_recv = b;
            rx_state = RX_CRC1;
            break;
        case RX_CRC1:
            rx_crc_recv |= (uint16_t)( (uint16_t)b << 8 );
            if( rx_crc_recv == rx_crc_calc )
            {
                frames_rx++;
                rx_dispatch( rx_type, rx_payload, rx_len, now_ms );
            }
            else
            {
                crc_errors++;
            }
            rx_reset( );
            break;
        default:
            rx_reset( );
            break;
    }
}

void cdc_init( void )
{
    tx_clear( );
    rx_reset( );
    tx_drops = 0;
    crc_errors = 0;
    frames_rx = 0;
    host_frames = 0;
    depth_stream_hz = 0;
    depth_stream_interval_ms = 0;
    depth_stream_next_ms = 0;
    last_usb_ready = 0;
}

void cdc_tick( uint32_t now_ms )
{
    uint8_t ready = (uint8_t)( api_usb_cdc_ready( ) ? 1 : 0 );
    uint8_t tmp[ 32 ];
    uint16_t n, i;
    int loops = 0;

    if( ready != last_usb_ready )
    {
        last_usb_ready = ready;
        if( !ready )
        {
            /* host reset / disconnect: stop streaming and drop stale TX/RX state */
            depth_stream_hz = 0;
            depth_stream_interval_ms = 0;
            tx_clear( );
            rx_reset( );
        }
    }

    /* drain the USB RX ring into the frame parser */
    while( loops++ < 32 )
    {
        n = api_usb_cdc_rx_pop( tmp, (uint16_t)sizeof( tmp ) );
        if( n == 0u ) break;
        for( i = 0; i < n; i++ ) rx_feed( tmp[ i ], now_ms );
    }

    /* unsolicited depth telemetry */
    if( ready && depth_stream_interval_ms != 0u && (int32_t)( now_ms - depth_stream_next_ms ) >= 0 )
    {
        uint8_t pl[ CDC_TELEMETRY_DEPTH_LEN ];
        int k;
        depth_stream_next_ms += depth_stream_interval_ms;
        if( (int32_t)( now_ms - depth_stream_next_ms ) > (int32_t)depth_stream_interval_ms * 2 )
        {
            depth_stream_next_ms = now_ms + depth_stream_interval_ms;
        }
        put_u32( pl, (uint32_t)sensor_scans );
        put_u32( pl + 4, now_ms );
        for( k = 0; k < (int)SENSOR_KEYS; k++ )
        {
            put_u16( pl + 8 + 2 * k, keys_get_depth( k ) );
        }
        cdc_send_frame( CDC_FRAME_DEPTH, pl, CDC_TELEMETRY_DEPTH_LEN );
    }

    /* flush the TX ring to EP6 bulk IN (one packet per tick, chunked in FS mode) */
    if( ready && !api_usb_cdc_tx_busy( ) )
    {
        uint16_t used = tx_used( );
        if( used > 0u )
        {
            uint16_t pkt = api_usb_cdc_packet_size( );
            uint16_t contig = (uint16_t)( CDC_TX_RING_SIZE - tx_tail );
            n = used;
            if( n > pkt ) n = pkt;
            if( n > contig ) n = contig;
            tx_zlp_needed = 0;
            if( api_usb_cdc_tx_packet( &tx_ring[ tx_tail ], n ) == 0 )
            {
                tx_tail = (uint16_t)( ( tx_tail + n ) & ( CDC_TX_RING_SIZE - 1u ) );
                if( n == pkt && tx_used( ) == 0u ) tx_zlp_needed = 1;
            }
        }
        else if( tx_zlp_needed )
        {
            if( api_usb_cdc_tx_packet( 0, 0 ) == 0 ) tx_zlp_needed = 0;
        }
    }
}
