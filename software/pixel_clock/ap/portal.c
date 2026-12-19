/* A single HTTP client, only on the SoftAP interface, before STA starts. */
#include <stdio.h>
#include <os/os.h>
#include <components/event.h>
#include <components/system.h>
#include <modules/wifi.h>
#include <components/netif.h>
#include <driver/aon_rtc.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include "clock_app.h"
#include "portal_form.h"
#include "nearby.h"
#include "../build/private/wifi_local.h"

#define TAG_PORTAL "setup"
#define HTML_HEAD "<!doctype html><html lang=zh-CN><meta charset=utf-8>" \
    "<meta name=viewport content='width=device-width, initial-scale=1'>" \
    "<title>像素时钟</title><main style='font:17px/1.7 system-ui;" \
    "max-width:400px;margin:10vh auto;padding:20px;color:#16332c'>"
static const char ok[]="HTTP/1.1 200 OK\r\n";
static const char headers[]="Content-Type: text/html; charset=utf-8\r\n"
    "Cache-Control: no-store\r\nX-Frame-Options: DENY\r\n"
    "Referrer-Policy: same-origin\r\nConnection: close\r\n\r\n";
static char request[3072];
static unsigned cancelled;

void pc_cancel_setup(void)
{
    __atomic_store_n(&cancelled,1u,__ATOMIC_RELEASE);
}

static int setup_cancelled(void)
{
    return __atomic_load_n(&cancelled,__ATOMIC_ACQUIRE)!=0;
}

/* Only the network worker touches the list. The event runs on another
 * task, so it only signals completion and never borrows stack pointers. */
static pc_nearby nearby;
static unsigned scan_done;

static bk_err_t on_scan_done(void *arg,event_module_t module,int id,void *data)
{
    (void)arg;
    (void)module;
    (void)id;
    (void)data;
    __atomic_store_n(&scan_done,1u,__ATOMIC_RELEASE);
    return BK_OK;
}

static void scan_before_ap(void)
{
    nearby.count=0;
    __atomic_store_n(&scan_done,0u,__ATOMIC_RELEASE);
    int rc=bk_event_register_cb(EVENT_MOD_WIFI,EVENT_WIFI_SCAN_DONE,on_scan_done,NULL);
    if (rc!=BK_OK) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 scan event rc=%d\r\n",rc);
        return;
    }
    wifi_scan_config_t config={0};
    rc=bk_wifi_scan_start(&config);
    if (rc==BK_OK) {
        uint64_t start=bk_aon_rtc_get_us();
        while (!__atomic_load_n(&scan_done,__ATOMIC_ACQUIRE) &&
               bk_aon_rtc_get_us()-start<6000000ULL)
            rtos_delay_milliseconds(50);
        if (__atomic_load_n(&scan_done,__ATOMIC_ACQUIRE)) {
            wifi_scan_result_t result={0};
            rc=bk_wifi_scan_get_result(&result);
            if (rc==BK_OK) {
                for (int i=0;result.aps && i<result.ap_num;i++) {
                    const wifi_scan_ap_info_t *ap=&result.aps[i];
                    if (ap->channel<1 || ap->channel>14 ||
                        ap->security<WIFI_SECURITY_WPA_TKIP ||
                        ap->security>WIFI_SECURITY_WPA3_WPA2_MIXED) continue;
                    pc_nearby_add(&nearby,ap->ssid,ap->rssi);
                }
                bk_wifi_scan_free_result(&result);
            }
        } else {
            BK_LOGW(TAG_PORTAL,"CLOCK5.2 scan timed out, manual entry available\r\n");
        }
    }
    bk_event_unregister_cb(EVENT_MOD_WIFI,EVENT_WIFI_SCAN_DONE,on_scan_done);
    bk_wifi_scan_stop();
    BK_LOGI(TAG_PORTAL,"CLOCK5.2 scan rc=%d networks=%u\r\n",rc,nearby.count);
}


static int timeout_fd(int fd,int opt,int ms)
{
#if LWIP_SO_SNDRCVTIMEO_NONSTANDARD
    int t=ms;
#else
    struct timeval t={.tv_sec=ms/1000,.tv_usec=(ms%1000)*1000};
#endif
    return lwip_setsockopt(fd,SOL_SOCKET,opt,&t,sizeof(t));
}

static void send_text(int fd,const char *text)
{
    size_t left=strlen(text);
    while (left && !setup_cancelled()) {
        int n=(int)lwip_send(fd,text,left,0);
        if (n<=0) break;
        left-=(size_t)n;
        text+=n;
    }
}

static void send_networks(int fd)
{
    if (!nearby.count) {
        send_text(fd,"<small>未找到可选网络，请手动输入 Wi-Fi 名称。</small>");
        return;
    }
    send_text(fd,"<label for=\"nearby\">附近的 Wi-Fi</label>"
                 "<select id=\"nearby\" onchange=\"document.getElementById('ssid').value=this.value\">"
                 "<option value=\"\">请选择网络，或在下方手动输入</option>");
    for (unsigned i=0;i<nearby.count;i++) {
        const pc_network *net=&nearby.items[i];
        char name[PC_ESCAPED_SIZE], row[2*PC_ESCAPED_SIZE+80];
        pc_escape_name(name,net->ssid);
        const char *signal=net->rssi>=-60 ? "强" : net->rssi>=-75 ? "中" : "弱";
        int n=snprintf(row,sizeof(row),"<option value=\"%s\">%s · %s</option>",name,name,signal);
        if (n>0 && (size_t)n<sizeof(row)) send_text(fd,row);
    }
    send_text(fd,"</select>");
}

static enum pc_result serve(int fd,pc_wifi *pending,int saved,uint64_t until)
{
    char *body=NULL;
    size_t used=0;
    int len=0;
    uint64_t start=bk_aon_rtc_get_us();
    if (timeout_fd(fd,SO_RCVTIMEO,1000) || timeout_fd(fd,SO_SNDTIMEO,1000)) return PC_ERROR;
    while (used<sizeof(request)-1 && bk_aon_rtc_get_us()-start<4000000u) {
        if (setup_cancelled()) return PC_CANCEL;
        int n=(int)lwip_recv(fd,request+used,sizeof(request)-1-used,0);
        if (setup_cancelled()) return PC_CANCEL;
        if (n<=0 || bk_aon_rtc_get_us()>=until) return PC_ERROR;
        if (memchr(request+used,0,(size_t)n)) break;
        used+=(size_t)n;
        request[used]=0;
        if (!body) {
            body=strstr(request,"\r\n\r\n");
            if (!body) continue;
            body+=4;
            len=parse_headers(request);
            if (len<0) break;
        }
        int received=(int)(request+used-body);
        if (received<len) continue;
        if (received!=len) break;
        if (!len) {
            send_text(fd,ok);
            send_text(fd,headers);
            send_text(fd,page_start);
            send_networks(fd);
            send_text(fd,page_fields);
            if (saved) send_text(fd,page_saved);
            send_text(fd,page_end);
            return PC_TIMEOUT; /* keep accepting */
        }
        int reuse=saved && !strcmp(body,"use=saved");
        if (!reuse && !parse_form(body,pending)) break;
        send_text(fd,ok);
        send_text(fd,headers);
        send_text(fd,HTML_HEAD "<h2>正在尝试连接</h2>热点即将断开，手机可以切回原网络。"
                  "灯板出现时间就表示校时成功。如果再次出现 AP，请重新连接热点并检查名称和密码。</main></html>");
        return reuse ? PC_REUSE : PC_SUBMIT;
    }
    send_text(fd,"HTTP/1.1 400 Bad Request\r\n");
    send_text(fd,headers);
    send_text(fd,HTML_HEAD "<h2>未提交</h2>请使用手机浏览器访问本机页面。"
              "网络名称 1～32 字节，密码 8～63 字节。<p><a href='/'>返回设置</a></main></html>");
    return PC_ERROR;
}

static enum pc_result listen_http(pc_wifi *pending,int saved)
{
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(80);
    addr.sin_addr.s_addr=inet_addr(PC_AP_IP);
    int fd=lwip_socket(AF_INET,SOCK_STREAM,0);
    if (fd<0) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP socket failed\r\n");
        return PC_ERROR;
    }
#ifdef SO_REUSEADDR
    int yes=1;
    lwip_setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
#endif
    if (timeout_fd(fd,SO_RCVTIMEO,100) ||
        lwip_bind(fd,(struct sockaddr *)&addr,sizeof(addr)) || lwip_listen(fd,2)) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 HTTP listen failed port=80\r\n");
        lwip_close(fd);
        return PC_ERROR;
    }
    __atomic_store_n(&cancelled,0u,__ATOMIC_RELEASE);
    pc_setup_ready();
    BK_LOGI(TAG_PORTAL,"CLOCK5.2 AP OPEN " PC_AP_NAME " http://" PC_AP_IP "/ 120s\r\n");
    uint64_t until=bk_aon_rtc_get_us()+PC_WINDOW_US;
    enum pc_result result=PC_TIMEOUT;
    while (!setup_cancelled() && bk_aon_rtc_get_us()<until) {
        int client=lwip_accept(fd,NULL,NULL);
        if (client<0) {
            rtos_delay_milliseconds(10);
            continue;
        }
        enum pc_result r=serve(client,pending,saved,until);
        memset(request,0,sizeof(request));
        lwip_close(client);
        if (r==PC_SUBMIT || r==PC_REUSE) {
            result=r;
            break;
        }
    }
    lwip_close(fd);
    if (setup_cancelled()) return PC_CANCEL;
    if (result==PC_SUBMIT || result==PC_REUSE) {
        for (unsigned i=0;i<12;i++) {
            rtos_delay_milliseconds(100);
            if (setup_cancelled()) return PC_CANCEL;
        }
    }
    return result;
}

enum pc_result pc_portal(pc_wifi *pending,int saved)
{
    scan_before_ap();
    netif_ip4_config_t ip={.ip=PC_AP_IP,.mask="255.255.255.0",
                            .gateway=PC_AP_IP,.dns=PC_AP_IP};
    wifi_ap_config_t cfg=WIFI_DEFAULT_AP_CONFIG();
    memcpy(cfg.ssid,PC_AP_NAME,sizeof(PC_AP_NAME));
    memset(cfg.password,0,sizeof(cfg.password));
    cfg.channel=6;
    cfg.security=WIFI_SECURITY_NONE;
    cfg.max_con=1;
    cfg.disable_dns_server=1;
    int rc=bk_netif_set_ip4_config(NETIF_IF_AP,&ip);
    if (rc!=BK_OK) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP IPv4 config rc=%d\r\n",rc);
        return PC_ERROR;
    }
    rc=bk_wifi_ap_set_config(&cfg);
    if (rc!=BK_OK) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP config rc=%d\r\n",rc);
        return PC_ERROR;
    }
    rc=bk_wifi_ap_start();
    if (rc!=BK_OK) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP start rc=%d\r\n",rc);
        return PC_ERROR;
    }

    int ready=0;
    for (unsigned i=0;i<50;i++) {
        netif_ip4_config_t current={0};
        if (bk_netif_get_ip4_config(NETIF_IF_AP,&current)==BK_OK &&
            !strcmp(current.ip,PC_AP_IP)) {
            ready=1;
            break;
        }
        rtos_delay_milliseconds(100);
    }
    enum pc_result result=PC_ERROR;
    if (ready) result=listen_http(pending,saved);
    else { BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP IPv4 not ready\r\n"); }
    while (bk_wifi_ap_stop()!=BK_OK) {
        BK_LOGW(TAG_PORTAL,"CLOCK5.2 AP stop retry\r\n");
        rtos_delay_milliseconds(1000);
    }
    return result;
}
