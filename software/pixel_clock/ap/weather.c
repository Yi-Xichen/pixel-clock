#include <stdio.h>
#include <time.h>
#include <os/os.h>
#include <components/system.h>
#include <driver/aon_rtc.h>
#include <easyflash.h>
#include <lwip/sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include "control.h"
#include "weather_ca.h"

#define WX_HOST "api.open-meteo.com"
#define WX_ENV "pc_weather_v1"
static beken_thread_t worker;
static beken_mutex_t guard;
static wx_state current;
static unsigned generation,manual_view;

void wx_manual(int active)
{
    __atomic_store_n(&manual_view,(unsigned)active,__ATOMIC_RELEASE);
}

void wx_read(wx_state *out)
{
    *out=(wx_state){0};
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    *out=current;
    rtos_unlock_mutex(&guard);
}

static int load_city(wx_city *c)
{
    size_t n=0;
    return ef_get_env_blob(WX_ENV,c,sizeof(*c),&n)==sizeof(*c) &&
           n==sizeof(*c) && wx_valid_city(c);
}

/* Display task is the only writer of configuration. Never lock across I/O. */
int wx_save(const char *wire)
{
    wx_city next,check;
    wx_state old;
    if (!guard || !worker || !wx_parse_city(wire,&next)) return 0;
    wx_read(&old);
    if (!memcmp(&next,&old.city,sizeof(next))) return 1;
    if (ef_set_env_blob(WX_ENV,&next,sizeof(next))!=EF_NO_ERR ||
        !load_city(&check) || memcmp(&next,&check,sizeof(next))) return 0;
    if (rtos_lock_mutex(&guard)!=BK_OK) return 0;
    current=(wx_state){.city=next};
    generation++;
    rtos_unlock_mutex(&guard);
    return 1;
}

static void coordinate(char *dst,size_t size,int32_t value)
{
    unsigned v=(unsigned)(value<0 ? -value : value);
    snprintf(dst,size,"%s%u.%04u",value<0?"-":"",v/10000u,v%10000u);
}

/* The SDK omits MBEDTLS_HAVE_TIME_DATE. Check every certificate against
 * synchronized UTC in addition to required chain and hostname validation. */
static int compare_time(const mbedtls_x509_time *t,const struct tm *utc)
{
    int v[]={t->year-(utc->tm_year+1900),t->mon-(utc->tm_mon+1),t->day-utc->tm_mday,
             t->hour-utc->tm_hour,t->min-utc->tm_min,t->sec-utc->tm_sec};
    for (unsigned i=0;i<6;i++) if (v[i]) return v[i];
    return 0;
}
static int verify_time(void *ctx,mbedtls_x509_crt *crt,int depth,uint32_t *flags)
{
    if (compare_time(&crt->valid_from,ctx)>0) *flags|=MBEDTLS_X509_BADCERT_FUTURE;
    if (compare_time(&crt->valid_to,ctx)<0) *flags|=MBEDTLS_X509_BADCERT_EXPIRED;
    if (*flags) {
        const struct tm *utc=ctx;
        BK_LOGW("weather","weather certificate depth=%d flags=0x%x utc=%04d-%02d-%02d\r\n",
                depth,(unsigned)*flags,utc->tm_year+1900,utc->tm_mon+1,utc->tm_mday);
    }
    return 0;
}

/* Only the weather worker uses these buffers. No allocations in display code. */
static char response[2048];
static int fetch(const wx_city *city,uint32_t utc,wx_sample *out,int *result,uint32_t *flags,unsigned *alert)
{
    char lat[16],lon[16],request[320];
    coordinate(lat,sizeof(lat),city->lat);
    coordinate(lon,sizeof(lon),city->lon);
    int size=snprintf(request,sizeof(request),
        "GET /v1/forecast?latitude=%s&longitude=%s&current=temperature_2m,weather_code,is_day"
        "&timeformat=unixtime&format=csv HTTP/1.0\r\nHost: " WX_HOST "\r\n"
        "User-Agent: PixelClock/" PC_VERSION "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",lat,lon);
    time_t stamp=(time_t)utc;
    struct tm date;
    if (!utc || !gmtime_r(&stamp,&date) || size<=0 || (size_t)size>=sizeof(request)) return 0;

    mbedtls_net_context sock;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    mbedtls_x509_crt root;
    mbedtls_net_init(&sock);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&config);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&rng);
    mbedtls_x509_crt_init(&root);
    int rc=0,ok=0;
    size_t used=0;
    if ((rc=mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&entropy,NULL,0)) ||
        (rc=mbedtls_x509_crt_parse(&root,wx_ca,sizeof(wx_ca))) ||
        (rc=mbedtls_ssl_config_defaults(&config,MBEDTLS_SSL_IS_CLIENT,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT))) goto done;
    /* Allow service endpoints with either RSA or ECDSA certificates. */
#if !defined(MBEDTLS_SHA384_C) || !defined(MBEDTLS_X509_RSASSA_PSS_SUPPORT)
#error "Weather requires the project mbedTLS configuration"
#endif
    static const int suites[]={
        MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
        MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,0};
    mbedtls_ssl_conf_ciphersuites(&config,suites);
    mbedtls_ssl_conf_rng(&config,mbedtls_ctr_drbg_random,&rng);
    mbedtls_ssl_conf_ca_chain(&config,&root,NULL);
    mbedtls_ssl_conf_authmode(&config,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_verify(&config,verify_time,&date);
    mbedtls_ssl_conf_read_timeout(&config,6000);
    if ((rc=mbedtls_ssl_setup(&ssl,&config)) || (rc=mbedtls_ssl_set_hostname(&ssl,WX_HOST))) goto done;
    if ((rc=mbedtls_net_connect(&sock,WX_HOST,"443",MBEDTLS_NET_PROTO_TCP))) {
        /* The SDK closes failed sockets without clearing the descriptor. */
        mbedtls_net_init(&sock);
        goto done;
    }
#if LWIP_SO_SNDRCVTIMEO_NONSTANDARD
    int timeout=6000;
#else
    struct timeval timeout={.tv_sec=6,.tv_usec=0};
#endif
    if ((rc=lwip_setsockopt(sock.fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout)))) goto done;
    mbedtls_ssl_set_bio(&ssl,&sock,mbedtls_net_send,mbedtls_net_recv,mbedtls_net_recv_timeout);
    struct sockaddr_in peer={0};
    socklen_t plen=sizeof(peer);
    if (!lwip_getpeername(sock.fd,(struct sockaddr *)&peer,&plen) && peer.sin_family==AF_INET) {
        const unsigned char *a=(const unsigned char *)&peer.sin_addr.s_addr;
        BK_LOGI("weather","weather peer=%u.%u.%u.%u\r\n",a[0],a[1],a[2],a[3]);
    }
    rc=mbedtls_ssl_handshake(&ssl);
    if (!rc || rc==MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
        *flags=mbedtls_ssl_get_verify_result(&ssl);
    if (rc || *flags) goto done;
    for (int sent=0;sent<size;sent+=rc) {
        rc=mbedtls_ssl_write(&ssl,(const unsigned char *)request+sent,(size_t)(size-sent));
        if (rc<=0) goto done;
    }
    uint64_t start=bk_aon_rtc_get_us();
    while (used<sizeof(response)-1 && bk_aon_rtc_get_us()-start<15000000u) {
        rc=mbedtls_ssl_read(&ssl,(unsigned char *)response+used,sizeof(response)-1-used);
        if (rc==0 || rc==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            response[used]=0;
            ok=wx_parse_response(response,utc,out);
            break;
        }
        if (rc<0 || memchr(response+used,0,(size_t)rc)) goto done;
        used+=(size_t)rc;
        /* A complete, authenticated current-only CSV row is sufficient.
         * Some servers close TCP without a TLS close_notify. */
        if (response[used-1]=='\n') {
            response[used]=0;
            if (wx_parse_response(response,utc,out)) { ok=1; break; }
        }
    }
done:
    /* SDK mbedTLS 3.5.2 retains the two-byte alert in ssl_msg.c.
     * Report only the description, never the TLS record contents. */
    if (rc==MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE &&
        ssl.MBEDTLS_PRIVATE(in_msgtype)==MBEDTLS_SSL_MSG_ALERT &&
        ssl.MBEDTLS_PRIVATE(in_msglen)==2 && ssl.MBEDTLS_PRIVATE(in_msg))
        *alert=ssl.MBEDTLS_PRIVATE(in_msg)[1];
    *result=ok ? 0 : rc;
    if (!ok) BK_LOGW("weather","weather request failed rc=%d bytes=%u verify=0x%x alert=%u state=%d\r\n",
                     rc,(unsigned)used,(unsigned)*flags,*alert,ssl.MBEDTLS_PRIVATE(state));
    mbedtls_net_free(&sock);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&config);
    mbedtls_x509_crt_free(&root);
    mbedtls_ctr_drbg_free(&rng);
    mbedtls_entropy_free(&entropy);
    return ok;
}

static void weather_worker(void *unused)
{
    (void)unused;
    unsigned seen=0,retry=60;
    uint64_t due=0;
    int online=0;
    for (;;) {
        rtos_delay_milliseconds(1000);
        enum pc_status net=pc_network_status();
        if (net!=PC_SYNCED && net!=PC_WAIT_NTP) { online=0; continue; }
        uint64_t now=bk_aon_rtc_get_us();
        uint32_t utc=wx_utc(pc_time_sample(),now);
        if (!utc || rtos_lock_mutex(&guard)!=BK_OK) continue;
        wx_city city=current.city;
        if (seen!=generation) { due=0; retry=60; seen=generation; }
        if (!online && current.failed) due=0;
        online=1;
        rtos_unlock_mutex(&guard);
        if (!city.version || now<due ||
            (!city.enabled && !__atomic_load_n(&manual_view,__ATOMIC_ACQUIRE))) continue;
        wx_sample latest={0};
        int result=0;
        uint32_t flags=0;
        unsigned alert=0;
        int ok=fetch(&city,utc,&latest,&result,&flags,&alert);
        if (rtos_lock_mutex(&guard)!=BK_OK) continue;
        if (seen==generation) {
            if (ok) current.data=latest;
            current.failed=!ok;
            current.result=result;
            current.verify_flags=flags;
            current.alert=alert;
        }
        rtos_unlock_mutex(&guard);
        due=bk_aon_rtc_get_us()+(ok?900u:retry)*1000000ULL;
        retry=ok ? 60 : retry>=480 ? 900 : retry*2;
        if (ok) BK_LOGI("weather","weather updated code=%u temp=%d C\r\n",latest.code,latest.degrees);
    }
}

int wx_start(void)
{
    int rc=rtos_init_mutex(&guard);
    if (rc!=BK_OK) return rc;
    wx_city city;
    if (load_city(&city)) current.city=city;
    return rtos_create_thread(&worker,5,"pc_weather",weather_worker,16384,0);
}
