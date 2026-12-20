/* cfgd - Linux hidraw backend (/dev/hidraw*) */
#include "hid.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct hid_dev
{
    int fd;
    int report_size;
    int prefix; /* try leading report-id 0 byte if plain write fails */
};

/* Parse the HID report descriptor enough to find the first top-level collection's
 * Usage Page (vendor collection 0xFF00 vs keyboard/consumer interfaces share VID/PID). */
static uint16_t hidraw_top_usage_page( int fd )
{
    int sz = 0;
    if( ioctl( fd, HIDIOCGRDESCSIZE, &sz ) != 0 || sz <= 0 || sz > HID_MAX_DESCRIPTOR_SIZE ) return 0;
    struct hidraw_report_descriptor rd;
    memset( &rd, 0, sizeof( rd ) );
    rd.size = (uint32_t)sz;
    if( ioctl( fd, HIDIOCGRDESC, &rd ) != 0 ) return 0;
    uint32_t i = 0, usage_page = 0;
    while( i < rd.size )
    {
        uint8_t b = rd.value[ i ];
        if( b == 0xFE ) /* long item */
        {
            if( i + 3 > rd.size ) break;
            uint32_t dlen = rd.value[ i + 1 ];
            i += 3 + dlen;
            continue;
        }
        uint32_t dsize = b & 3u;
        if( dsize == 3u ) dsize = 4u;
        if( i + 1 + dsize > rd.size ) break;
        uint32_t data = 0;
        for( uint32_t k = 0; k < dsize; k++ ) data |= (uint32_t)rd.value[ i + 1 + k ] << ( 8u * k );
        uint8_t type = (uint8_t)( ( b >> 2 ) & 3u );
        uint8_t tag = (uint8_t)( b >> 4 );
        if( type == 1u && tag == 0u ) usage_page = data & 0xFFFFu;      /* Global Usage Page */
        if( type == 0u && tag == 10u ) return (uint16_t)usage_page;      /* Main Collection */
        i += 1u + dsize;
    }
    return (uint16_t)( usage_page & 0xFFFFu );
}

int hid_enumerate( int (*cb)( const hid_info_t *info, void *user ), void *user )
{
    int count = 0;
    char path[ 64 ];
    for( int i = 0; i < 64; i++ )
    {
        snprintf( path, sizeof( path ), "/dev/hidraw%d", i );
        int fd = open( path, O_RDWR | O_NONBLOCK );
        if( fd < 0 ) continue;
        hid_info_t info;
        memset( &info, 0, sizeof( info ) );
        snprintf( info.path, sizeof( info.path ), "%s", path );
        struct hidraw_devinfo di;
        memset( &di, 0, sizeof( di ) );
        if( ioctl( fd, HIDIOCGRAWINFO, &di ) == 0 )
        {
            info.vid = (uint16_t)di.vendor;
            info.pid = (uint16_t)di.product;
        }
        info.usage_page = hidraw_top_usage_page( fd );
        char name[ 128 ];
        memset( name, 0, sizeof( name ) );
        if( ioctl( fd, HIDIOCGRAWNAME( sizeof( name ) ), name ) >= 0 )
        {
            snprintf( info.product, sizeof( info.product ), "%s", name );
        }
        close( fd );
        count++;
        if( cb && cb( &info, user ) == 0 )
        {
            break;
        }
    }
    return count;
}

int hid_find( uint16_t vid, uint16_t pid, uint16_t usage_page, hid_info_t *out )
{
    int found = 0;
    /* Prefer exact usage_page match when requested; descriptor parse failures (usage_page==0)
     * are only used as a last-resort fallback. */
    /* two-pass scan through hidraw nodes */
    for( int pass = 0; pass < 2 && !found; pass++ )
    {
        char path[ 64 ];
        for( int i = 0; i < 64; i++ )
        {
            snprintf( path, sizeof( path ), "/dev/hidraw%d", i );
            int fd = open( path, O_RDWR | O_NONBLOCK );
            if( fd < 0 ) continue;
            hid_info_t info;
            memset( &info, 0, sizeof( info ) );
            snprintf( info.path, sizeof( info.path ), "%s", path );
            struct hidraw_devinfo di;
            memset( &di, 0, sizeof( di ) );
            if( ioctl( fd, HIDIOCGRAWINFO, &di ) == 0 )
            {
                info.vid = (uint16_t)di.vendor;
                info.pid = (uint16_t)di.product;
            }
            if( info.vid == vid && info.pid == pid )
            {
                info.usage_page = hidraw_top_usage_page( fd );
                char name[ 128 ];
                memset( name, 0, sizeof( name ) );
                if( ioctl( fd, HIDIOCGRAWNAME( sizeof( name ) ), name ) >= 0 )
                    snprintf( info.product, sizeof( info.product ), "%s", name );
                int ok = ( usage_page == 0 ) ? 1 :
                         ( pass == 0 ? ( info.usage_page == usage_page )
                                     : ( info.usage_page == 0 ) );
                if( ok ) { *out = info; found = 1; }
            }
            close( fd );
            if( found ) break;
        }
    }
    return found ? 0 : -1;
}

hid_dev_t *hid_open( const char *path, int report_size )
{
    int fd = open( path, O_RDWR | O_NONBLOCK );
    if( fd < 0 )
    {
        return NULL;
    }
    hid_dev_t *dev = (hid_dev_t *)calloc( 1, sizeof( hid_dev_t ) );
    if( !dev )
    {
        close( fd );
        return NULL;
    }
    dev->fd = fd;
    dev->report_size = report_size;
    dev->prefix = 0;
    return dev;
}

void hid_close( hid_dev_t *dev )
{
    if( !dev ) return;
    if( dev->fd >= 0 ) close( dev->fd );
    free( dev );
}

int hid_write( hid_dev_t *dev, const uint8_t *data, int len )
{
    if( !dev || dev->fd < 0 ) return -1;
    if( len > dev->report_size ) len = dev->report_size;
    if( dev->prefix )
    {
        uint8_t tmp[ 512 ];
        if( len + 1 > (int)sizeof( tmp ) ) return -1;
        tmp[ 0 ] = 0;
        memcpy( tmp + 1, data, (size_t)len );
        ssize_t n = write( dev->fd, tmp, (size_t)( len + 1 ) );
        return n < 0 ? -1 : len;
    }
    ssize_t n = write( dev->fd, data, (size_t)len );
    if( n < 0 && ( errno == EINVAL || errno == EMSGSIZE ) )
    {
        uint8_t tmp[ 512 ];
        if( len + 1 <= (int)sizeof( tmp ) )
        {
            tmp[ 0 ] = 0;
            memcpy( tmp + 1, data, (size_t)len );
            n = write( dev->fd, tmp, (size_t)( len + 1 ) );
            if( n >= 0 )
            {
                dev->prefix = 1;
                return len;
            }
        }
        return -1;
    }
    return n < 0 ? -1 : (int)n;
}

int hid_get_feature( hid_dev_t *dev, uint8_t *buf, int len )
{
    if( !dev || dev->fd < 0 || len < 1 || len > 512 ) return -1;
    return ioctl( dev->fd, HIDIOCGFEATURE( len ), buf ) < 0 ? -1 : 0;
}

int hid_set_feature( hid_dev_t *dev, const uint8_t *buf, int len )
{
    if( !dev || dev->fd < 0 || len < 1 || len > 512 ) return -1;
    uint8_t tmp[ 512 ];
    memcpy( tmp, buf, (size_t)len );
    return ioctl( dev->fd, HIDIOCSFEATURE( len ), tmp ) < 0 ? -1 : 0;
}

int hid_read_timeout( hid_dev_t *dev, uint8_t *buf, int len, int timeout_ms )
{
    if( !dev || dev->fd < 0 || len <= 0 ) return -1;
    struct pollfd pfd;
    pfd.fd = dev->fd;
    pfd.events = POLLIN;
    int pr = poll( &pfd, 1, timeout_ms );
    if( pr == 0 ) return 0;
    if( pr < 0 ) return -1;
    uint8_t tmp[ 1024 ];
    ssize_t n = read( dev->fd, tmp, sizeof( tmp ) );
    if( n < 0 )
    {
        if( errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ) return 0;
        return -1;
    }
    int rn = (int)n;
    if( rn == dev->report_size + 1 && tmp[ 0 ] == 0 )
    {
        memmove( tmp, tmp + 1, (size_t)dev->report_size );
        rn = dev->report_size;
    }
    if( rn > len ) rn = len;
    memcpy( buf, tmp, (size_t)rn );
    return rn;
}
