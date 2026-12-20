#pragma once
#include <string.h>

static inline int header_is(const char *name,const char *lower)
{
    while (*name && *lower) {
        unsigned char c=*name++;
        if (c>='A' && c<='Z') c+='a'-'A';
        if (c!=*lower++) return 0;
    }
    return !*name && !*lower;
}

static inline int pc_http_host(const char *value,const char *ip)
{
    size_t n=strlen(ip);
    return !strncmp(value,ip,n) && (!value[n] || !strcmp(value+n,":80"));
}

/* Consume a complete CRLF-terminated header block. Zero for GET,
 * positive body size for same-origin POST, negative for rejection. */
static inline int pc_http_form_headers(char *s,const char *host_ip,const char *post_line,unsigned max_body)
{
    char *end=strstr(s,"\r\n");
    if (!end) return -1;
    *end=0;
    int post=!strcmp(s,post_line);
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
            if (host++ || !pc_http_host(v,host_ip)) return -1;
        } else if (header_is(s,"origin")) {
            if (origin++ || strncmp(v,"http://",7) || !pc_http_host(v+7,host_ip)) return -1;
        } else if (header_is(s,"content-type")) {
            if (form++ || !header_is(v,"application/x-www-form-urlencoded")) return -1;
        } else if (header_is(s,"content-length")) {
            if (len!=-1 || !*v) return -1;
            len=0;
            while (*v) {
                if (*v<'0' || *v>'9') return -1;
                len=len*10+(*v++-'0');
                if ((unsigned)len>max_body) return -1;
            }
        } else if (header_is(s,"transfer-encoding")) return -1;
    }
    if (!host) return -1;
    if (!post) return len<=0 ? 0 : -1;
    return origin && form && len>0 ? len : -1;
}
