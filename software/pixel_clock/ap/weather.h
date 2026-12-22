#pragma once
#include <stdint.h>
#include <string.h>
#include "matrix.h"
#include "clock_app.h"

/* Coordinates in 1/10000 degree. Hex keeps the UTF-8 label out of JSON syntax. */
typedef struct {
    int32_t lat,lon;
    uint8_t version,enabled;
    char name[98];
} wx_city;
typedef struct {
    uint32_t stamp;
    int degrees;
    unsigned code,day;
} wx_sample;
typedef struct {
    wx_city city;
    wx_sample data;
    unsigned failed;
    int result;
    uint32_t verify_flags;
    unsigned alert;
} wx_state;

static inline int wx_number(const char **cursor,unsigned digits,int sign,int64_t *out)
{
    const char *s=*cursor;
    int negative=sign && *s=='-';
    if (negative) s++;
    if (*s<'0' || *s>'9') return 0;
    int64_t n=0;
    while (*s>='0' && *s<='9') {
        if (!digits--) return 0;
        n=n*10+(*s++-'0');
    }
    *cursor=s;
    *out=negative ? -n : n;
    return 1;
}

static inline int wx_valid_city(const wx_city *c)
{
    if (c->version!=1 || c->enabled>1 || c->lat < -900000 || c->lat>900000 ||
        c->lon < -1800000 || c->lon>1800000) return 0;
    unsigned n=0;
    while (n<sizeof(c->name) && c->name[n]) {
        char v=c->name[n++];
        if (!(v>='0' && v<='9') && !(v>='a' && v<='f')) return 0;
    }
    return n>=2 && n<=96 && !(n&1);
}

static inline int wx_parse_city(const char *p,wx_city *out)
{
    int64_t lat,lon;
    if ((*p!='0' && *p!='1') || p[1]!=',') return 0;
    wx_city c={.version=1,.enabled=(uint8_t)(*p-'0')};
    p+=2;
    if (!wx_number(&p,7,1,&lat) || *p++!=',' ||
        !wx_number(&p,7,1,&lon) || *p++!=',' || strlen(p)>96) return 0;
    c.lat=(int32_t)lat;
    c.lon=(int32_t)lon;
    memcpy(c.name,p,strlen(p));
    if (!wx_valid_city(&c)) return 0;
    *out=c;
    return 1;
}

static inline uint32_t wx_utc(uint64_t sample,uint64_t rtc)
{
    if (!sample) return 0;
    uint64_t seconds=(rtc/1000u+sample-1u)/1000u;
    const uint64_t offset=2208988800ULL+PC_ZONE_MS/1000u;
    return seconds>offset && seconds-offset<=UINT32_MAX ? (uint32_t)(seconds-offset) : 0;
}

/* 0 unavailable, 1 current, 2 cached. Use model time, not last retry time. */
static inline unsigned wx_quality(const wx_state *w,uint32_t utc,enum pc_status net)
{
    uint32_t t=w->data.stamp;
    if (!utc || !t || (t>utc && t-utc>300) ||
        (utc>t && utc-t>7200)) return 0;
    return w->failed || (net!=PC_SYNCED && net!=PC_WAIT_NTP) ||
           (utc>t && utc-t>1800) ? 2 : 1;
}

/* Reset the entire interval on any user override, AP, artwork or sleep. */
static inline unsigned wx_phase(uint64_t *start,uint64_t now,int eligible)
{
    if (!eligible) { *start=0; return 0; }
    if (!*start || now<*start) *start=now;
    unsigned tick=(unsigned)((now-*start)%35000000u);
    return tick<30000000u ? 0 : 1+(tick-30000000u)/250000u;
}

static inline int wx_valid_code(unsigned c)
{
    return c<=3 || c==45 || c==48 || c==51 || c==53 || c==55 || c==56 ||
        c==57 || c==61 || c==63 || c==65 || c==66 || c==67 || c==71 ||
        c==73 || c==75 || c==77 || (c>=80 && c<=82) || c==85 || c==86 ||
        c==95 || c==96 || c==99;
}

/* Open-Meteo current-only CSV, UNIX seconds and Celsius, one complete row.
 * Avoid a floating-point printf/scanf dependency on the MCU. */
static inline int wx_parse_response(const char *s,uint32_t utc,wx_sample *out)
{
    if (strncmp(s,"HTTP/1.1 200 ",13) && strncmp(s,"HTTP/1.0 200 ",13)) return 0;
    const char *p=strstr(s,"\r\n\r\n");
    if (!p || !(p=strstr(p+4,"\ntime,temperature_2m ("))) return 0;
    static const char header[]="time,temperature_2m (°C),weather_code (wmo code),is_day ()";
    if (strncmp(++p,header,sizeof(header)-1)) return 0;
    const char *end=p+sizeof(header)-1;
    if (*end=='\r') end++;
    if (*end!='\n') return 0;
    p=end+1;
    int64_t stamp,deg,code;
    if (!wx_number(&p,10,0,&stamp) || *p++!=',' || stamp<1 || stamp>UINT32_MAX ||
        stamp>(int64_t)utc+300 || stamp+7200<utc) return 0;
    int neg=*p=='-';
    if (!wx_number(&p,2,1,&deg)) return 0;
    if (*p=='.') {
        p++;
        if (*p<'0' || *p>'9') return 0;
        if (*p>='5') deg+=neg ? -1 : 1;
        while (*p>='0' && *p<='9') p++;
    }
    if (deg < -99 || deg>99 || *p++!=',' || !wx_number(&p,2,0,&code) ||
        !wx_valid_code((unsigned)code) || *p++!=',' || (*p!='0' && *p!='1')) return 0;
    unsigned day=(unsigned)(*p++-'0');
    if (*p=='\r') p++;
    if (*p!='\n' || p[1]) return 0;
    *out=(wx_sample){(uint32_t)stamp,(int)deg,(unsigned)code,day};
    return 1;
}

void wx_manual(int active);
int wx_start(void);
int wx_save(const char *wire);
void wx_read(wx_state *out);
