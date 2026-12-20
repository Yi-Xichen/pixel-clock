#include <stdio.h>
#include <os/os.h>
#include <components/system.h>
#include <driver/aon_rtc.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include "gallery.h"
#include "http_form.h"
#include "../build/private/canvas_page.h"

static beken_mutex_t guard;
static beken_thread_t web_task;
static uint32_t sta_address;
static pc_player player;
static char request[PC_MAX_FORM+2048];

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

static void reply(int fd,const char *status,const char *body)
{
    char header[256];
    size_t length=strlen(body);
    int n=snprintf(header,sizeof(header),"HTTP/1.1 %s\r\nContent-Type: text/html; charset=utf-8\r\n"
        "Content-Length: %u\r\nCache-Control: no-store\r\nX-Frame-Options: DENY\r\nConnection: close\r\n\r\n",
        status,(unsigned)length);
    if (n>0 && (size_t)n<sizeof(header) && send_all(fd,header,(size_t)n))
        send_all(fd,body,length);
}

static void handle(int fd,uint32_t address,const char *ip)
{
    size_t used=0;
    char *body=NULL;
    int length=-1;
    uint64_t start=bk_aon_rtc_get_us();
    if (timeout_fd(fd,SO_RCVTIMEO) || timeout_fd(fd,SO_SNDTIMEO)) return;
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
        if (!length) {
            reply(fd,"200 OK",canvas_html);
            return;
        }
        pc_clip next;
        int clock=!strcmp(body,"mode=clock");
        if (!clock && !pc_parse_clip(body,received,&next)) break;
        if (publish(clock ? NULL : &next)) reply(fd,"204 No Content","");
        else reply(fd,"503 Service Unavailable","");
        return;
    }
    reply(fd,"400 Bad Request","");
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
    int rc=rtos_init_mutex(&guard);
    if (rc!=BK_OK) return rc;
    return rtos_create_thread(&web_task,6,"pc_canvas",canvas_worker,6144,0);
}
