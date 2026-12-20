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
#include <easyflash.h>
#include "portal.h"
#include "canvas.h"
#include <lwip/inet.h>

#define WIFI_ENV "pc_wifi_v1"
#define TRIAL_TIMEOUT (40ULL*1000000u)

#define NET_TAG "clocknet"
#define SYNC_INTERVAL (6ULL*3600u*1000000u)
#define SYNC_RETRY (60ULL*1000000u)
#define BOOT_TIMEOUT (20ULL*1000000u)
#define RECONNECT_TIMEOUT (90ULL*1000000u)

static beken_thread_t net_task;
static uint64_t time_sample;
static beken_mutex_t time_guard;
static unsigned net_state,setup_requested;

uint64_t pc_time_sample(void)
{
    if (!time_guard || rtos_lock_mutex(&time_guard)!=BK_OK) return 0;
    uint64_t sample=time_sample;
    rtos_unlock_mutex(&time_guard);
    return sample;
}

void pc_request_setup(void)
{
    __atomic_store_n(&setup_requested,1u,__ATOMIC_RELEASE);
}

static int setup_pending(void)
{
    return __atomic_load_n(&setup_requested,__ATOMIC_ACQUIRE)!=0;
}

static void network_delay(unsigned ms)
{
    while (ms && !setup_pending()) {
        unsigned wait=ms>100 ? 100 : ms;
        rtos_delay_milliseconds(wait);
        ms-=wait;
    }
}

enum pc_status pc_network_status(void)
{
    return (enum pc_status)__atomic_load_n(&net_state,__ATOMIC_ACQUIRE);
}

static void set_status(enum pc_status state)
{
    __atomic_store_n(&net_state,(unsigned)state,__ATOMIC_RELEASE);
}

void pc_setup_ready(void)
{
    set_status(PC_SETUP);
}

static int load_saved(pc_wifi *out)
{
    size_t size=0;
    return ef_get_env_blob(WIFI_ENV,out,sizeof(*out),&size)==sizeof(*out) &&
           size==sizeof(*out) && pc_wifi_valid(out);
}

static int save_verified(const pc_wifi *wifi)
{
    pc_wifi check={0};
    return ef_set_env_blob(WIFI_ENV,wifi,sizeof(*wifi))==EF_NO_ERR &&
           load_saved(&check) && !memcmp(&check,wifi,sizeof(check));
}

static int start_station(const pc_wifi *wifi)
{
    wifi_sta_config_t cfg=WIFI_DEFAULT_STA_CONFIG();
    if (sizeof(wifi->ssid)>sizeof(cfg.ssid) || sizeof(wifi->password)>sizeof(cfg.password))
        return -1;
    memset(cfg.ssid,0,sizeof(cfg.ssid));
    memset(cfg.password,0,sizeof(cfg.password));
    memcpy(cfg.ssid,wifi->ssid,sizeof(wifi->ssid));
    memcpy(cfg.password,wifi->password,sizeof(wifi->password));
    cfg.auto_reconnect_count=0;  /* SDK: unlimited */
    cfg.auto_reconnect_timeout=0;
    cfg.disable_auto_reconnect_after_disconnect=0;
    int rc=bk_wifi_sta_set_config(&cfg);
    if (rc==BK_OK) rc=bk_wifi_sta_start();
    return rc;
}

static uint32_t station_address(const pc_wifi *expected)
{
    netif_ip4_config_t ip={0};
    if (bk_netif_get_ip4_config(NETIF_IF_STA,&ip)!=BK_OK ||
        !ip.ip[0] || !strcmp(ip.ip,"0.0.0.0")) return 0;
    /* Check the associated SSID before trusting an address after a switch. */
    uint32_t address=inet_addr(ip.ip);
    if (!expected) return address;
    wifi_link_status_t link={0};
    return bk_wifi_sta_get_link_status(&link)==BK_OK &&
           (link.state==WIFI_LINKSTATE_STA_CONNECTED || link.state==WIFI_LINKSTATE_STA_GOT_IP) &&
           !strncmp(link.ssid,expected->ssid,sizeof(expected->ssid)) ? address : 0;
}

static uint64_t query_server(const char *host)
{
    struct addrinfo hints={0}, *addr=NULL;
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_DGRAM;
    if (lwip_getaddrinfo(host,"123",&hints,&addr)!=0 || !addr) return 0;

    uint64_t sample=0;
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
    pc_wifi good={0}, active={0};
    enum { JOIN_BOOT, JOIN_TRIAL, JOIN_BACKGROUND } mode=JOIN_BOOT;
    int online=0, started=0;
    uint64_t join_since=0, next_sync=0;
    rtos_delay_milliseconds(1000);
    int saved=load_saved(&good);
    int setup=!saved;
    if (saved) active=good;
    BK_LOGI(NET_TAG,"CLOCK5.2 BOOT saved=%u\r\n",(unsigned)saved);
    for (;;) {
        if (setup_pending()) {
            pc_canvas_address(0);
            if (started && bk_wifi_sta_stop()!=BK_OK) {
                rtos_delay_milliseconds(500);
                continue;
            }
            started=online=0;
            setup=1;
        }
        if (setup) {
            __atomic_store_n(&setup_requested,0u,__ATOMIC_RELEASE);
            set_status(PC_JOINING);
            enum pc_result result=pc_portal(&active,saved);
            __atomic_store_n(&setup_requested,0u,__ATOMIC_RELEASE);
            set_status(PC_JOINING);
            if (result==PC_ERROR) {
                BK_LOGW(NET_TAG,"CLOCK5.2 AP startup failed\r\n");
                if (!saved) {
                    rtos_delay_milliseconds(5000);
                    continue;
                }
            }
            if (result==PC_CANCEL) {
                BK_LOGI(NET_TAG,"CLOCK5.2 KEY1 exit AP\r\n");
            } else if (result==PC_TIMEOUT) {
                BK_LOGI(NET_TAG,"CLOCK5.2 AP timeout\r\n");
            }
            if (result==PC_SUBMIT) {
                mode=JOIN_TRIAL;
            } else if (saved) {
                /* Leaving the open AP must not loop back into it. */
                active=good;
                mode=JOIN_BACKGROUND;
            } else {
                set_status(PC_OFFLINE);
                BK_LOGI(NET_TAG,"CLOCK7 offline, hold KEY1 for WiFi\r\n");
                while (!setup_pending()) rtos_delay_milliseconds(100);
                continue;
            }
            setup=0;
        }
        if (!started) {
            int rc=start_station(&active);
            if (rc!=BK_OK) {
                BK_LOGW(NET_TAG,"CLOCK5.2 STA start rc=%d\r\n",rc);
                bk_wifi_sta_stop();
                setup=(mode!=JOIN_BACKGROUND);
                network_delay(setup ? 500 : 10000);
                continue;
            }
            started=1;
            join_since=bk_aon_rtc_get_us();
            BK_LOGI(NET_TAG,"CLOCK5.2 WIFI joining trial=%u\r\n",(unsigned)(mode==JOIN_TRIAL));
        }
        uint64_t now=bk_aon_rtc_get_us();
        uint32_t address=station_address(online ? NULL : &active);
        pc_canvas_address(address);
        if (!address) {
            if (online) {
                online=0;
                join_since=now;
                set_status(PC_JOINING);
                BK_LOGW(NET_TAG,"CLOCK5.2 WIFI offline, synced=%u\r\n",pc_time_sample()!=0u?1u:0u);
            }
            uint64_t timeout=(mode==JOIN_BOOT) ? BOOT_TIMEOUT :
                             (mode==JOIN_TRIAL) ? TRIAL_TIMEOUT : RECONNECT_TIMEOUT;
            if (now-join_since>=timeout) {
                int rc=bk_wifi_sta_stop();
                BK_LOGW(NET_TAG,"CLOCK5.2 join timeout, stop STA rc=%d\r\n",rc);
                if (rc==BK_OK) {
                    started=0;
                    setup=(mode!=JOIN_BACKGROUND);
                }
                join_since=now;
            }
        } else {
            if (!online) {
                if (mode==JOIN_TRIAL) {
                    if (saved && !memcmp(&good,&active,sizeof(good))) {
                        BK_LOGI(NET_TAG,"CLOCK5.2 config unchanged\r\n");
                    } else if (save_verified(&active)) {
                        good=active;
                        saved=1;
                        BK_LOGI(NET_TAG,"CLOCK5.2 config saved\r\n");
                    } else {
                        BK_LOGW(NET_TAG,"CLOCK5.2 save failed, using RAM only\r\n");
                    }
                }
                mode=JOIN_BACKGROUND;
                online=1;
                next_sync=0;
                set_status(PC_WAIT_NTP);
                BK_LOGI(NET_TAG,"CLOCK5.2 WIFI got IPv4\r\n");
            }
            if (now>=next_sync) {
                uint64_t sample=0;
                for (unsigned i=0;i<sizeof(servers)/sizeof(servers[0]);++i) {
                    sample=query_server(servers[i]);
                    if (sample || setup_pending()) break;
                }
                now=bk_aon_rtc_get_us();
                if (sample) {
                    if (rtos_lock_mutex(&time_guard)!=BK_OK) {
                        network_delay(500);
                        continue;
                    }
                    time_sample=sample;
                    rtos_unlock_mutex(&time_guard);
                    set_status(PC_SYNCED);
                    unsigned sec=pc_local_seconds(sample,now);
                    BK_LOGI(NET_TAG,"CLOCK5.2 NTP OK UTC+8 %02u:%02u:%02u\r\n",
                            sec/3600u,(sec/60u)%60u,sec%60u);
                    next_sync=now+SYNC_INTERVAL;
                } else {
                    set_status(PC_WAIT_NTP);
                    BK_LOGW(NET_TAG,"CLOCK5.2 NTP unavailable, retry in 60s\r\n");
                    next_sync=now+SYNC_RETRY;
                }
            }
        }
        network_delay(online || mode==JOIN_BACKGROUND ? 2000 : 500);
    }
}

int pc_network_start(void)
{
    int rc=rtos_init_mutex(&time_guard);
    if (rc!=BK_OK) return rc;
    return rtos_create_thread(&net_task,6,"pc_net",network_worker,8192,0);
}
