#ifndef PC_PORTAL_FORM_H
#define PC_PORTAL_FORM_H
#include "portal.h"

static int hex_digit(unsigned char c)
{
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}

static int decode(char *out, size_t cap, const char *src)
{
    size_t n=0;
    while (*src) {
        unsigned char c=*src++;
        if (c=='+') c=' ';
        else if (c=='%') {
            if (!src[0] || !src[1]) return 0;
            int hi=hex_digit(src[0]), lo=hex_digit(src[1]);
            if (hi<0 || lo<0) return 0;
            c=(unsigned char)((hi<<4)|lo);
            src+=2;
        }
        if (c<32 || c==127 || n>=cap-1) return 0;
        out[n++]=(char)c;
    }
    out[n]=0;
    return n!=0;
}

static int parse_form(char *body, pc_wifi *out)
{
    pc_wifi tmp={0};
    for (;;) {
        char *next=strchr(body,'&');
        if (next) *next++=0;
        if (!strncmp(body,"ssid=",5) && !tmp.ssid[0]) {
            if (!decode(tmp.ssid,sizeof(tmp.ssid),body+5)) return 0;
        } else if (!strncmp(body,"password=",9) && !tmp.password[0]) {
            if (!decode(tmp.password,sizeof(tmp.password),body+9)) return 0;
        } else return 0;
        if (!next) break;
        body=next;
    }
    if (!pc_wifi_valid(&tmp)) return 0;
    *out=tmp;
    return 1;
}

#include "http_form.h"
static int parse_headers(char *s)
{
    return pc_http_form_headers(s,PC_AP_IP,"POST /wifi HTTP/1.1",384);
}
#endif
