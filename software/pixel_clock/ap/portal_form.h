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

static int header_is(const char *name,const char *lower)
{
    while (*name && *lower) {
        unsigned char c=*name++;
        if (c>='A' && c<='Z') c+='a'-'A';
        if (c!=*lower++) return 0;
    }
    return !*name && !*lower;
}

/* Consume a complete CRLF-terminated header block. Zero for GET,
 * positive body size for same-origin POST, negative for rejection. */
static int parse_headers(char *s)
{
    char *end=strstr(s,"\r\n");
    if (!end) return -1;
    *end=0;
    int post=!strcmp(s,"POST /wifi HTTP/1.1");
    if (!post && strcmp(s,"GET / HTTP/1.1")) return -1;
    int host=0, origin=0, form=0, len=-1;
    for (s=end+2; *s; s=end+2) {
        end=strstr(s,"\r\n");
        if (!end) return -1;
        if (end==s) break;
        *end=0;
        char *v=strchr(s,':');
        if (!v || v==s || *s==' ' || *s=='\t') return -1;
        *v++=0;
        while (*v==' ' || *v=='\t') v++;
        if (header_is(s,"host")) {
            if (host++ || (strcmp(v,PC_AP_IP) && strcmp(v,PC_AP_IP ":80"))) return -1;
        } else if (header_is(s,"origin")) {
            if (origin++ || (strcmp(v,"http://" PC_AP_IP) &&
                              strcmp(v,"http://" PC_AP_IP ":80"))) return -1;
        } else if (header_is(s,"content-type")) {
            if (form++ || !header_is(v,"application/x-www-form-urlencoded")) return -1;
        } else if (header_is(s,"content-length")) {
            if (len!=-1 || !*v) return -1;
            len=0;
            while (*v) {
                if (*v<'0' || *v>'9') return -1;
                len=len*10+(*v++-'0');
                if (len>384) return -1;
            }
        } else if (header_is(s,"transfer-encoding")) return -1;
    }
    if (!host) return -1;
    if (!post) return len<=0 ? 0 : -1;
    return origin && form && len>0 ? len : -1;
}
#endif
