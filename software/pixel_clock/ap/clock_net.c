/* The clock task never waits for DNS, DHCP or UDP. */
#include <stdint.h>
#include <string.h>
#include <os/os.h>
#include <components/system.h>
#include <modules/wifi.h>
#include <components/netif.h>
#include <driver/aon_rtc.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include "clock_app.h"
#include "../build/private/wifi_local.h"

#define NET_TAG "clocknet"
#define SYNC_INTERVAL (6ULL*3600u*1000000u)
#define SYNC_RETRY (60ULL*1000000u)
#define JOIN_TIMEOUT (90ULL*1000000u)

static beken_thread_t net_task;
static uint32_t time_sample;
static unsigned net_state;

uint32_t pc_time_sample(void)
{
    return __atomic_load_n(&time_sample,__ATOMIC_ACQUIRE);
}

enum pc_status pc_network_status(void)
{
    return (enum pc_status)__atomic_load_n(&net_state,__ATOMIC_ACQUIRE);
}

static void set_status(enum pc_status state)
{
    __atomic_store_n(&net_state,(unsigned)state,__ATOMIC_RELEASE);
}

static int start_station(void)
{
    wifi_sta_config_t cfg=WIFI_DEFAULT_STA_CONFIG();
    if (sizeof(pc_ssid)>sizeof(cfg.ssid) || sizeof(pc_key)>sizeof(cfg.password))
        return -1;
    memset(cfg.ssid,0,sizeof(cfg.ssid));
    memset(cfg.password,0,sizeof(cfg.password));
    memcpy(cfg.ssid,pc_ssid,sizeof(pc_ssid));
    memcpy(cfg.password,pc_key,sizeof(pc_key));
    cfg.auto_reconnect_count=0;  /* SDK: unlimited */
    cfg.auto_reconnect_timeout=0;
    cfg.disable_auto_reconnect_after_disconnect=0;
    int rc=bk_wifi_sta_set_config(&cfg);
    if (rc==BK_OK) rc=bk_wifi_sta_start();
    return rc;
}

static int has_address(void)
{
    netif_ip4_config_t ip={0};
    return bk_netif_get_ip4_config(NETIF_IF_STA,&ip)==BK_OK &&
           ip.ip[0] && strcmp(ip.ip,"0.0.0.0")!=0;
}

static uint32_t query_server(const char *host)
{
    struct addrinfo hints={0}, *addr=NULL;
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_DGRAM;
    if (lwip_getaddrinfo(host,"123",&hints,&addr)!=0 || !addr) return 0;

    uint32_t sample=0;
    int fd=lwip_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (fd>=0) {
#if LWIP_SO_SNDRCVTIMEO_NONSTANDARD
        int timeout=2500;
#else
        struct timeval timeout={.tv_sec=2,.tv_usec=500000};
#endif
        if (lwip_setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))==0 &&
            lwip_connect(fd,addr->ai_addr,addr->ai_addrlen)==0) {
            uint8_t req[48], response[128];
            uint64_t sent=bk_aon_rtc_get_us();
            pc_ntp_request(req,sent);
            if (lwip_send(fd,req,sizeof(req),0)==48) {
                int n=(int)lwip_recv(fd,response,sizeof(response),0);
                sample=pc_ntp_sample(response,n,req,sent,bk_aon_rtc_get_us());
            }
        }
        lwip_close(fd);
    }
    lwip_freeaddrinfo(addr);
    return sample;
}

static void network_worker(void *arg)
{
    (void)arg;
    static const char *const servers[]={"ntp.aliyun.com","time.cloudflare.com"};
    int started=0, online=0;
    uint64_t join_since=0, next_sync=0;
    rtos_delay_milliseconds(1000);
    for (;;) {
        if (!started) {
            int rc=start_station();
            if (rc!=BK_OK) {
                BK_LOGW(NET_TAG,"CLOCK4 STA start rc=%d, retry in 10s\r\n",rc);
                rtos_delay_milliseconds(10000);
                continue;
            }
            started=1;
            join_since=bk_aon_rtc_get_us();
            BK_LOGI(NET_TAG,"CLOCK4 WIFI joining\r\n");
        }
        uint64_t now=bk_aon_rtc_get_us();
        if (!has_address()) {
            if (online) {
                online=0;
                join_since=now;
                set_status(PC_JOINING);
                BK_LOGW(NET_TAG,"CLOCK4 WIFI offline, synced=%u\r\n",pc_time_sample()!=0u?1u:0u);
            }
            /* First let the SDK reconnect. Recover from a stuck join/DHCP. */
            if (now-join_since>=JOIN_TIMEOUT) {
                int rc=bk_wifi_sta_stop();
                BK_LOGW(NET_TAG,"CLOCK4 no IPv4, restart STA rc=%d\r\n",rc);
                if (rc==BK_OK) started=0;
                join_since=now;
            }
        } else {
            if (!online) {
                online=1;
                next_sync=0;
                set_status(PC_WAIT_NTP);
                BK_LOGI(NET_TAG,"CLOCK4 WIFI got IPv4\r\n");
            }
            if (now>=next_sync) {
                uint32_t sample=0;
                for (unsigned i=0;i<sizeof(servers)/sizeof(servers[0]);++i) {
                    sample=query_server(servers[i]);
                    if (sample) break;
                }
                now=bk_aon_rtc_get_us();
                if (sample) {
                    __atomic_store_n(&time_sample,sample,__ATOMIC_RELEASE);
                    set_status(PC_SYNCED);
                    unsigned sec=pc_local_seconds(sample,now);
                    BK_LOGI(NET_TAG,"CLOCK4 NTP OK UTC+8 %02u:%02u:%02u\r\n",
                            sec/3600u,(sec/60u)%60u,sec%60u);
                    next_sync=now+SYNC_INTERVAL;
                } else {
                    set_status(PC_WAIT_NTP);
                    BK_LOGW(NET_TAG,"CLOCK4 NTP unavailable, retry in 60s\r\n");
                    next_sync=now+SYNC_RETRY;
                }
            }
        }
        rtos_delay_milliseconds(2000);
    }
}

int pc_network_start(void)
{
    return rtos_create_thread(&net_task,6,"pc_net",network_worker,6144,0);
}
