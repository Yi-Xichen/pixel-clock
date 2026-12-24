#include <stdio.h>
#include <os/os.h>
#include <components/system.h>
#include <driver/aon_rtc.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include <modules/wifi.h>
#include "control.h"
#include "clock_app.h"
#include "gallery.h"
#include "http_form.h"
#include "../build/private/canvas_page.h"

static beken_mutex_t guard;
static beken_thread_t web_task;
static beken_thread_t udp_task;
static uint32_t sta_address;
static pc_player player;
static char request[PC_MAX_FORM+2048];

/* One HTTP worker, one display task. No sockets or flash writes while
 * holding guard. Acknowledge a change after publishing the new view. */
static pc_command mailbox;
static char mailbox_pixels[MATRIX_COUNT];
static pc_art web_art[PC_ART_SLOTS];
static unsigned taken,ready;
static pc_state latest;
static char preview_rgb[MATRIX_COUNT*3+1];
static char response[1600];
static uint64_t boot_us;

pc_command pc_web_take(void)
{
    pc_command cmd={0};
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return cmd;
    if (!taken && mailbox.field) {
        cmd=mailbox;
        taken=1;
    }
    rtos_unlock_mutex(&guard);
    return cmd;
}

void pc_web_report(const pc_state *state,const uint32_t *frame,matrix_layout layout,
                   const pc_art *album)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    latest=*state;
    if (!ready || (taken && (mailbox.field==PC_STORE || mailbox.field==PC_ERASE)))
        memcpy(web_art,album,sizeof(web_art));
    if (frame) {
        pc_preview(preview_rgb,frame,layout);
        ready=1;
    }
    if (taken) {
        mailbox.field=PC_NONE;
        taken=0;
    }
    rtos_unlock_mutex(&guard);
}

static int apply_command(pc_command cmd)
{
    if (rtos_lock_mutex(&guard)!=BK_OK) return 0;
    int queued=!mailbox.field;
    if (queued) {
        mailbox=cmd;
        /* The HTTP request buffer may be reused after a timeout. Keep
         * pixel data owned by the mailbox until the display task replies. */
        if (cmd.field==PC_WEATHER) {
            /* Validated coordinates plus a maximum of 96 hex digits. */
            memcpy(mailbox_pixels,cmd.pixels,strlen(cmd.pixels)+1);
            mailbox.pixels=mailbox_pixels;
        } else if (cmd.field==PC_STORE) {
            memcpy(mailbox_pixels,cmd.pixels,sizeof(mailbox_pixels));
            mailbox.pixels=mailbox_pixels;
        }
    }
    rtos_unlock_mutex(&guard);
    if (!queued) return 0;
    for (unsigned i=0;i<60;i++) {
        rtos_delay_milliseconds(10);
        if (rtos_lock_mutex(&guard)!=BK_OK) return 0;
        int done=!mailbox.field;
        if (!done && !taken && i==59) mailbox.field=PC_NONE;
        rtos_unlock_mutex(&guard);
        if (done) return 1;
    }
    return 0;
}

static uint32_t address_now(void)
{
    return __atomic_load_n(&sta_address,__ATOMIC_ACQUIRE);
}

void pc_canvas_address(uint32_t address)
{
    __atomic_store_n(&sta_address,address,__ATOMIC_RELEASE);
}

static int publish(const pc_clip *clip)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return 0;
    pc_player_start(&player,clip,bk_aon_rtc_get_us());
    rtos_unlock_mutex(&guard);
    return 1;
}

void pc_canvas_clock(void) { publish(NULL); }

void pc_canvas_preset(unsigned animated,unsigned index)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    pc_load_preset(&player,animated,index,bk_aon_rtc_get_us());
    rtos_unlock_mutex(&guard);
}

void pc_canvas_intro(unsigned id,unsigned effect,const pc_art *art)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    pc_play_intro(&player,id,effect,art,bk_aon_rtc_get_us());
    rtos_unlock_mutex(&guard);
}

void pc_cancel_intro(void)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    if (player.intro) pc_player_start(&player,NULL,bk_aon_rtc_get_us());
    rtos_unlock_mutex(&guard);
}

void pc_canvas_pause(void)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return;
    pc_player_pause(&player,bk_aon_rtc_get_us());
    rtos_unlock_mutex(&guard);
}

int pc_canvas_read(pc_view *view)
{
    if (!guard || rtos_lock_mutex(&guard)!=BK_OK) return 0;
    int changed=pc_player_read(&player,bk_aon_rtc_get_us(),&view->revision,
                               &view->ceiling,&view->image);
    view->animated=player.period_us!=0;
    view->preset=player.preset;
    view->paused=player.paused;
    view->intro=player.intro;
    rtos_unlock_mutex(&guard);
    return changed;
}

static int timeout_fd(int fd,int opt)
{
#if LWIP_SO_SNDRCVTIMEO_NONSTANDARD
    int timeout=1000;
#else
    struct timeval timeout={.tv_sec=1,.tv_usec=0};
#endif
    return lwip_setsockopt(fd,SOL_SOCKET,opt,&timeout,sizeof(timeout));
}

static int send_all(int fd,const char *data,size_t length)
{
    while (length) {
        int n=(int)lwip_send(fd,data,length,0);
        if (n<=0) return 0;
        data+=n;
        length-=(size_t)n;
    }
    return 1;
}

static int reply(int fd,const char *status,const char *body,int keep_alive)
{
    char header[256];
    size_t length=strlen(body);
    const char *type=body==response ? "application/json" : "text/html";
    int n=snprintf(header,sizeof(header),"HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\n"
        "Content-Length: %u\r\nCache-Control: no-store\r\nX-Frame-Options: DENY\r\n"
        "Connection: %s\r\n\r\n",
        status,type,(unsigned)length,keep_alive ? "keep-alive" : "close");
    if (n<=0 || (size_t)n>=sizeof(header) || !send_all(fd,header,(size_t)n))
        return 0;
    return send_all(fd,body,length);
}

/* Serialize only the signal level. Never expose station credentials. */
static int signal_dbm(uint64_t now)
{
    static uint64_t next;
    static int rssi;
    if (now>=next) {
        wifi_link_status_t link={0};
        rssi=bk_wifi_sta_get_link_status(&link)==BK_OK &&
              link.rssi<0 && link.rssi>-128 ? link.rssi : 0;
        next=now+5000000u;
    }
    return rssi;
}

static int state_json(const char *ip)
{
    uint64_t sample=pc_time_sample();
    uint64_t now=bk_aon_rtc_get_us();
    int signal=signal_dbm(now);
    wx_state wx;
    wx_read(&wx);
    uint32_t utc=wx_utc(sample,now);
    unsigned quality=wx_quality(&wx,utc,pc_network_status());
    if (rtos_lock_mutex(&guard)!=BK_OK) return 0;
    pc_state v=latest;
    /* Copy the pixel string to the far end of the response buffer. */
    char *pixels=response+sizeof(response)-sizeof(preview_rgb);
    memcpy(pixels,preview_rgb,sizeof(preview_rgb));
    unsigned ok=ready;
    rtos_unlock_mutex(&guard);
    if (!ok) return 0;
    size_t room=sizeof(response)-sizeof(preview_rgb);
    int n=snprintf(response,room,
        "{\"version\":\"" PC_VERSION "\",\"udp\":1,\"ip\":\"%s\",\"rssi\":%d,\"uptime\":%u,"
        "\"time\":%u,\"date\":%u,\"synced\":%u,\"font\":%u,\"tint\":%u,"
        "\"level\":%u,\"h12\":%u,\"blink\":%u,\"power\":%u,\"mode\":%u,"
        "\"boot\":%u,\"effect\":%u,\"intro\":%u,\"filled\":%u,"
        "\"timer\":%u,\"off\":%u,\"wake\":%u,"
        "\"weather\":%u,\"wxOn\":%u,\"wxName\":\"%s\",\"lat\":%d,\"lon\":%d,"
        "\"quality\":%u,\"temp\":%d,\"code\":%u,\"day\":%u,\"stamp\":%u,\"wxFail\":%u,"
        "\"wxRc\":%d,\"wxVerify\":%u,\"wxAlert\":%u,"
        "\"preset\":%u,\"paused\":%u,\"save\":%u,\"rgb\":\"",
        ip,signal,(unsigned)((now-boot_us)/1000000u),pc_local_seconds(sample,now),
        pc_month_day(sample,now),pc_network_status()==PC_SYNCED ? 1u : 0u,
        v.font,v.tint,v.level,v.h12,v.blink,v.power,v.mode,
        v.boot,v.effect,v.intro,v.filled,v.timer,v.off,v.wake,
        v.weather,wx.city.enabled,wx.city.name,(int)wx.city.lat,(int)wx.city.lon,
        quality,wx.data.degrees,wx.data.code,wx.data.day,wx.data.stamp,wx.failed,
        wx.result,(unsigned)wx.verify_flags,wx.alert,v.preset,v.paused,v.save);
    if (n<=0 || (size_t)n+3u>room) return 0;
    memmove(response+n,pixels,sizeof(preview_rgb)-1);
    memcpy(response+n+sizeof(preview_rgb)-1,"\"}",3);
    return 1;
}

static int album_json(void)
{
    if (rtos_lock_mutex(&guard)!=BK_OK) return 0;
    int ok=ready && pc_album_json(response,sizeof(response),web_art);
    rtos_unlock_mutex(&guard);
    return ok;
}

static void handle(int fd,uint32_t address,const char *ip)
{
    enum { HTTP_BURST = 8 };
    unsigned served=0;
    if (timeout_fd(fd,SO_RCVTIMEO) || timeout_fd(fd,SO_SNDTIMEO)) return;
    for (;;) {
        size_t used=0;
        char *body=NULL;
        int length=-1;
        uint64_t start=bk_aon_rtc_get_us();
        int completed=0;
        while (used<sizeof(request)-1 && bk_aon_rtc_get_us()-start<4000000u) {
            int n=(int)lwip_recv(fd,request+used,sizeof(request)-1-used,0);
            if (n<=0 || address!=address_now()) return;
            if (memchr(request+used,0,(size_t)n)) break;
            used+=(size_t)n;
            request[used]=0;
            if (!body) {
                body=strstr(request,"\r\n\r\n");
                if (!body) continue;
                body+=4;
                length=pc_http_form_headers(request,ip,"POST /draw HTTP/1.1",PC_MAX_FORM);
                if (length<0) break;
            }
            size_t received=(size_t)(request+used-body);
            if (received<(size_t)length) continue;
            if (received!=(size_t)length) break;
            int keep=served+1u<HTTP_BURST;
            if (!length) {
                if (!reply(fd,"200 OK",canvas_html,keep)) return;
                completed=1;
                break;
            }
            pc_clip next;
            pc_command cmd=pc_parse_command(body);
            if (cmd.field==PC_STORE || cmd.field==PC_ERASE || !strcmp(body,"album=1")) {
                if ((!cmd.field || apply_command(cmd)) && album_json()) {
                    if (!reply(fd,"200 OK",response,keep)) return;
                } else if (!reply(fd,"503 Service Unavailable","",keep)) return;
            } else if (cmd.field || !strcmp(body,"state=1")) {
                if ((!cmd.field || apply_command(cmd)) && state_json(ip)) {
                    if (!reply(fd,"200 OK",response,keep)) return;
                } else if (!reply(fd,"503 Service Unavailable","",keep)) return;
            } else if (pc_parse_clip(body,received,&next)) {
                if (publish(&next)) {
                    if (!reply(fd,"204 No Content","",keep)) return;
                } else if (!reply(fd,"503 Service Unavailable","",keep)) return;
            } else break;
            completed=1;
            break;
        }
        if (!completed) {
            reply(fd,"400 Bad Request","",0);
            return;
        }
        served++;
        if (served>=HTTP_BURST) return;
    }
}
static int listen_at(uint32_t address)
{
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(80);
    addr.sin_addr.s_addr=address;
    int fd=lwip_socket(AF_INET,SOCK_STREAM,0);
    if (fd<0) return -1;
#ifdef SO_REUSEADDR
    int yes=1;
    lwip_setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
#endif
    if (timeout_fd(fd,SO_RCVTIMEO) ||
        lwip_bind(fd,(struct sockaddr *)&addr,sizeof(addr)) || lwip_listen(fd,2)) {
        lwip_close(fd);
        return -1;
    }
    return fd;
}

#define PC_UDP_PORT 8192u
#define PC_UDP_PACKET (8u+MATRIX_COUNT)

static uint32_t udp_u32(const unsigned char *p)
{
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|
           ((uint32_t)p[2]<<8)|p[3];
}

/* Best-effort frame path for music streaming. HTTP remains the control path. */
static void udp_worker(void *unused)
{
    (void)unused;
    for (;;) {
        int fd=lwip_socket(AF_INET,SOCK_DGRAM,0);
        if (fd<0) {
            BK_LOGW("canvas","CLOCK6 UDP socket failed, retry in 5s\r\n");
            rtos_delay_milliseconds(5000);
            continue;
        }
        struct sockaddr_in addr={0};
        addr.sin_family=AF_INET;
        addr.sin_port=htons(PC_UDP_PORT);
        addr.sin_addr.s_addr=htonl(INADDR_ANY);
        if (lwip_bind(fd,(struct sockaddr *)&addr,sizeof(addr))<0) {
            lwip_close(fd);
            BK_LOGW("canvas","CLOCK6 UDP bind failed, retry in 5s\r\n");
            rtos_delay_milliseconds(5000);
            continue;
        }
        timeout_fd(fd,SO_RCVTIMEO);
        BK_LOGI("canvas","CLOCK6 UDP frame port %u\r\n",(unsigned)PC_UDP_PORT);
        unsigned char packet[PC_UDP_PACKET];
        char body[7+MATRIX_COUNT+1];
        uint32_t last=0;
        int have_last=0;
        for (;;) {
            struct sockaddr_in from={0};
            socklen_t from_length=sizeof(from);
            int n=(int)lwip_recvfrom(fd,packet,sizeof(packet),0,
                                     (struct sockaddr *)&from,&from_length);
            if (n<=0) continue;
            if ((unsigned)n!=PC_UDP_PACKET || memcmp(packet,"PCU1",4)) continue;
            uint32_t sequence=udp_u32(packet+4);
            if (have_last && (int32_t)(sequence-last)<=0) continue;
            memcpy(body,"pixels=",7);
            memcpy(body+7,packet+8,MATRIX_COUNT);
            body[7+MATRIX_COUNT]=0;
            pc_clip next;
            if (!pc_parse_clip(body,7+MATRIX_COUNT,&next)) continue;
            if (!publish(&next)) continue;
            last=sequence;
            have_last=1;
        }
    }
}

static void canvas_worker(void *unused)
{
    (void)unused;
    for (;;) {
        uint32_t address=address_now();
        if (!address) { rtos_delay_milliseconds(500); continue; }
        int fd=listen_at(address);
        if (fd<0) {
            BK_LOGW("canvas","CLOCK6 canvas listen failed, retry in 5s\r\n");
            rtos_delay_milliseconds(5000);
            continue;
        }
        const unsigned char *b=(const unsigned char *)&address;
        char ip[16];
        snprintf(ip,sizeof(ip),"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);
        BK_LOGI("canvas","CLOCK6 CANVAS http://%s/\r\n",ip);
        while (address==address_now()) {
            int client=lwip_accept(fd,NULL,NULL);
            if (client>=0) {
                handle(client,address,ip);
                lwip_close(client);
            } else rtos_delay_milliseconds(10);
        }
        lwip_close(fd);
    }
}

int pc_canvas_start(void)
{
    boot_us=bk_aon_rtc_get_us();
    int rc=rtos_init_mutex(&guard);
    if (rc!=BK_OK) return rc;
    rc=rtos_create_thread(&web_task,6,"pc_canvas",canvas_worker,6144,0);
    if (rc!=BK_OK) return rc;
    rc=rtos_create_thread(&udp_task,6,"pc_udp",udp_worker,4096,0);
    if (rc!=BK_OK)
        BK_LOGW("canvas","CLOCK6 UDP task failed %d, HTTP remains available\r\n",rc);
    return BK_OK;
}
