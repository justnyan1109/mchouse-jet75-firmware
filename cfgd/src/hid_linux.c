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

typedef struct
{
    uint16_t vid, pid;
    hid_info_t *out;
    int found;
} find_ctx_t;

static int find_cb( const hid_info_t *info, void *user )
{
    find_ctx_t *c = (find_ctx_t *)user;
    if( info->vid == c->vid && info->pid == c->pid )
    {
        *c->out = *info;
        c->found = 1;
        return 0;
    }
    return 1;
}

int hid_find( uint16_t vid, uint16_t pid, uint16_t usage_page, hid_info_t *out )
{
    (void)usage_page; /* usage page is not exposed by hidraw without parsing the report descriptor */
    find_ctx_t c;
    c.vid = vid;
    c.pid = pid;
    c.out = out;
    c.found = 0;
    hid_enumerate( find_cb, &c );
    return c.found ? 0 : -1;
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
