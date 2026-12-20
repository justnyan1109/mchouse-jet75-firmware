/* cfgd - Windows HID backend (SetupAPI + hid.dll) */
#include "hid.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* {4d1e55b2-f16f-11cf-88cb-001111000030} */
static const GUID CFG_HID_GUID =
    { 0x4d1e55b2, 0xf16f, 0x11cf, { 0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 } };

struct hid_dev
{
    HANDLE h;
    HANDLE ev;
    int report_size;
    int in_len;       /* ReadFile buffer size */
    int out_len;      /* WriteFile buffer size */
    int feat_len;     /* HIDP_CAPS.FeatureReportByteLength (incl. report id) */
    int prefix;       /* output buffer needs leading report-id 0 byte */
};

static int query_caps( HANDLE h, hid_info_t *info )
{
    HIDD_ATTRIBUTES attr;
    attr.Size = sizeof( attr );
    if( !HidD_GetAttributes( h, &attr ) )
    {
        return -1;
    }
    info->vid = attr.VendorID;
    info->pid = attr.ProductID;
    info->release = attr.VersionNumber;
    PHIDP_PREPARSED_DATA pp = NULL;
    if( HidD_GetPreparsedData( h, &pp ) )
    {
        HIDP_CAPS caps;
        if( HidP_GetCaps( pp, &caps ) == HIDP_STATUS_SUCCESS )
        {
            info->usage_page = caps.UsagePage;
            info->usage = caps.Usage;
            info->input_len = caps.InputReportByteLength;
            info->output_len = caps.OutputReportByteLength;
        }
        HidD_FreePreparsedData( pp );
    }
    wchar_t wprod[ 128 ];
    wprod[ 0 ] = 0;
    if( HidD_GetProductString( h, wprod, sizeof( wprod ) ) )
    {
        WideCharToMultiByte( CP_UTF8, 0, wprod, -1, info->product, sizeof( info->product ), NULL, NULL );
    }
    return 0;
}

int hid_enumerate( int (*cb)( const hid_info_t *info, void *user ), void *user )
{
    HDEVINFO set = SetupDiGetClassDevsA( &CFG_HID_GUID, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE );
    if( set == INVALID_HANDLE_VALUE )
    {
        return -1;
    }
    int count = 0;
    SP_DEVICE_INTERFACE_DATA did;
    did.cbSize = sizeof( did );
    for( DWORD idx = 0; SetupDiEnumDeviceInterfaces( set, NULL, &CFG_HID_GUID, idx, &did ); idx++ )
    {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailA( set, &did, NULL, 0, &need, NULL );
        if( need == 0 ) continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *det = (SP_DEVICE_INTERFACE_DETAIL_DATA_A *)malloc( need );
        if( !det ) continue;
        det->cbSize = sizeof( SP_DEVICE_INTERFACE_DETAIL_DATA_A );
        if( !SetupDiGetDeviceInterfaceDetailA( set, &did, det, need, &need, NULL ) )
        {
            free( det );
            continue;
        }
        hid_info_t info;
        memset( &info, 0, sizeof( info ) );
        snprintf( info.path, sizeof( info.path ), "%s", det->DevicePath );
        free( det );

        HANDLE h = CreateFileA( info.path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL );
        if( h != INVALID_HANDLE_VALUE )
        {
            query_caps( h, &info );
            CloseHandle( h );
        }
        count++;
        if( cb && cb( &info, user ) == 0 )
        {
            break;
        }
    }
    SetupDiDestroyDeviceInfoList( set );
    return count;
}

typedef struct
{
    uint16_t vid, pid, usage_page;
    hid_info_t *out;
    int found;
} find_ctx_t;

static int find_cb( const hid_info_t *info, void *user )
{
    find_ctx_t *c = (find_ctx_t *)user;
    if( info->vid == c->vid && info->pid == c->pid && ( c->usage_page == 0 || info->usage_page == c->usage_page ) )
    {
        *c->out = *info;
        c->found = 1;
        return 0;
    }
    return 1;
}

int hid_find( uint16_t vid, uint16_t pid, uint16_t usage_page, hid_info_t *out )
{
    find_ctx_t c;
    c.vid = vid;
    c.pid = pid;
    c.usage_page = usage_page;
    c.out = out;
    c.found = 0;
    hid_enumerate( find_cb, &c );
    return c.found ? 0 : -1;
}

hid_dev_t *hid_open( const char *path, int report_size )
{
    HANDLE h = CreateFileA( path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL );
    if( h == INVALID_HANDLE_VALUE )
    {
        return NULL;
    }
    hid_dev_t *dev = (hid_dev_t *)calloc( 1, sizeof( hid_dev_t ) );
    if( !dev )
    {
        CloseHandle( h );
        return NULL;
    }
    dev->h = h;
    dev->ev = CreateEventA( NULL, TRUE, FALSE, NULL );
    dev->report_size = report_size;
    hid_info_t info;
    memset( &info, 0, sizeof( info ) );
    query_caps( h, &info );
    dev->in_len = info.input_len > 0 ? info.input_len : report_size + 1;
    dev->out_len = info.output_len > 0 ? info.output_len : report_size + 1;
    dev->prefix = ( dev->out_len >= report_size + 1 ) ? 1 : 0;
    {
        PHIDP_PREPARSED_DATA pp = NULL;
        dev->feat_len = 0;
        if( HidD_GetPreparsedData( h, &pp ) )
        {
            HIDP_CAPS caps;
            if( HidP_GetCaps( pp, &caps ) == HIDP_STATUS_SUCCESS ) dev->feat_len = caps.FeatureReportByteLength;
            HidD_FreePreparsedData( pp );
        }
    }
    if( !dev->ev )
    {
        CloseHandle( h );
        free( dev );
        return NULL;
    }
    return dev;
}

void hid_close( hid_dev_t *dev )
{
    if( !dev ) return;
    if( dev->ev ) CloseHandle( dev->ev );
    if( dev->h != INVALID_HANDLE_VALUE ) CloseHandle( dev->h );
    free( dev );
}

static int overlapped_write( hid_dev_t *dev, const uint8_t *buf, int len )
{
    OVERLAPPED ov;
    memset( &ov, 0, sizeof( ov ) );
    ResetEvent( dev->ev );
    ov.hEvent = dev->ev;
    DWORD wr = 0;
    BOOL ok = WriteFile( dev->h, buf, (DWORD)len, &wr, &ov );
    DWORD err = ok ? 0 : GetLastError( );
    if( !ok && err != ERROR_IO_PENDING )
    {
        return -1;
    }
    if( !ok )
    {
        if( WaitForSingleObject( dev->ev, 1000 ) != WAIT_OBJECT_0 )
        {
            CancelIo( dev->h );
            /* Wait for the cancelled IRP to complete before ov/dev->ev go out of scope. */
            WaitForSingleObject( dev->ev, 1000 );
            (void)GetOverlappedResult( dev->h, &ov, &wr, FALSE );
            return -1;
        }
        if( !GetOverlappedResult( dev->h, &ov, &wr, FALSE ) )
        {
            return -1;
        }
    }
    return (int)wr;
}

int hid_write( hid_dev_t *dev, const uint8_t *data, int len )
{
    if( !dev ) return -1;
    if( len > dev->report_size ) len = dev->report_size;
    if( dev->prefix )
    {
        uint8_t tmp[ 512 ];
        if( len + 1 > (int)sizeof( tmp ) ) return -1;
        tmp[ 0 ] = 0;
        memcpy( tmp + 1, data, (size_t)len );
        int n = overlapped_write( dev, tmp, len + 1 );
        if( n < 0 )
        {
            /* some drivers want the raw payload without the report-id byte */
            n = overlapped_write( dev, data, len );
        }
        return n < 0 ? -1 : len;
    }
    int n = overlapped_write( dev, data, len );
    if( n < 0 )
    {
        uint8_t tmp[ 512 ];
        if( len + 1 > (int)sizeof( tmp ) ) return -1;
        tmp[ 0 ] = 0;
        memcpy( tmp + 1, data, (size_t)len );
        n = overlapped_write( dev, tmp, len + 1 );
    }
    return n < 0 ? -1 : len;
}

int hid_get_feature( hid_dev_t *dev, uint8_t *buf, int len )
{
    if( !dev || len < 1 || len > 512 ) return -1;
    uint8_t tmp[ 512 ];
    memset( tmp, 0, sizeof( tmp ) );
    tmp[ 0 ] = buf[ 0 ];
    int need = dev->feat_len > len ? dev->feat_len : len;
    if( need > (int)sizeof( tmp ) ) need = (int)sizeof( tmp );
    if( !HidD_GetFeature( dev->h, tmp, (DWORD)need ) ) return -1;
    memcpy( buf, tmp, (size_t)len );
    return 0;
}

int hid_set_feature( hid_dev_t *dev, const uint8_t *buf, int len )
{
    if( !dev || len < 1 || len > 512 ) return -1;
    return HidD_SetFeature( dev->h, (PVOID)buf, (DWORD)len ) ? 0 : -1;
}

int hid_read_timeout( hid_dev_t *dev, uint8_t *buf, int len, int timeout_ms )
{
    if( !dev || len <= 0 ) return -1;
    uint8_t tmp[ 1024 ];
    int rlen = dev->in_len;
    if( rlen < len ) rlen = len;
    if( rlen > (int)sizeof( tmp ) ) rlen = (int)sizeof( tmp );
    OVERLAPPED ov;
    memset( &ov, 0, sizeof( ov ) );
    ResetEvent( dev->ev );
    ov.hEvent = dev->ev;
    DWORD rd = 0;
    BOOL ok = ReadFile( dev->h, tmp, (DWORD)rlen, &rd, &ov );
    DWORD err = ok ? 0 : GetLastError( );
    if( !ok && err != ERROR_IO_PENDING )
    {
        return -1;
    }
    if( !ok )
    {
        DWORD w = WaitForSingleObject( dev->ev, (DWORD)timeout_ms );
        if( w != WAIT_OBJECT_0 )
        {
            CancelIo( dev->h );
            WaitForSingleObject( dev->ev, 1000 );
            (void)GetOverlappedResult( dev->h, &ov, &rd, FALSE );
            return 0; /* timeout, IRP fully cancelled before stack OVERLAPPED expires */
        }
        if( !GetOverlappedResult( dev->h, &ov, &rd, FALSE ) )
        {
            return -1;
        }
    }
    int n = (int)rd;
    /* strip leading report-id 0 if present */
    if( n == dev->report_size + 1 && tmp[ 0 ] == 0 )
    {
        memmove( tmp, tmp + 1, (size_t)dev->report_size );
        n = dev->report_size;
    }
    if( n > len ) n = len;
    memcpy( buf, tmp, (size_t)n );
    return n;
}
