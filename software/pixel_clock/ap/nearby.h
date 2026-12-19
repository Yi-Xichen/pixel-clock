#ifndef PC_NEARBY_H
#define PC_NEARBY_H

#include <stddef.h>
#include <string.h>
#include "portal.h"

#define PC_NEARBY_MAX 20u
#define PC_ESCAPED_SIZE (32u*6u+1u)

typedef struct {
    char ssid[33];
    int rssi;
} pc_network;

typedef struct {
    pc_network items[PC_NEARBY_MAX];
    unsigned count;
} pc_nearby;

/* An SSID may contain arbitrary bytes. Only offer names that the HTML
 * form can round-trip faithfully. Reject invalid UTF-8 and controls. */
static int pc_name_ok(const char *name)
{
    const unsigned char *p=(const unsigned char *)name;
    unsigned n=0;
    while (n<32 && p[n]) {
        unsigned c=p[n++], extra, low=0x80, high=0xbf;
        if (c<32 || c==127) return 0;
        if (c<128) continue;
        if (c<0xc2 || c>0xf4) return 0;
        extra=(c<0xe0) ? 1 : (c<0xf0) ? 2 : 3;
        if (c==0xe0) low=0xa0;
        if (c==0xed) high=0x9f;
        if (c==0xf0) low=0x90;
        if (c==0xf4) high=0x8f;
        if (n+extra>32 || p[n]<low || p[n]>high) return 0;
        n++;
        while (--extra) {
            if ((p[n++] & 0xc0)!=0x80) return 0;
        }
    }
    return n && !p[n] && strcmp(name,PC_AP_NAME)!=0;
}

static void pc_nearby_add(pc_nearby *list,const char *ssid,int rssi)
{
    if (!pc_name_ok(ssid)) return;
    unsigned i=0;
    while (i<list->count && strcmp(list->items[i].ssid,ssid)) i++;
    if (i<list->count) {
        if (list->items[i].rssi>=rssi) return;
    } else if (i<PC_NEARBY_MAX) {
        list->count++;
    } else {
        i--;
        if (list->items[i].rssi>=rssi) return;
    }
    while (i && list->items[i-1].rssi<rssi) {
        list->items[i]=list->items[i-1];
        i--;
    }
    memcpy(list->items[i].ssid,ssid,strlen(ssid)+1);
    list->items[i].rssi=rssi;
}

/* Escape both the quoted value and the visible option label. */
static void pc_escape_name(char out[PC_ESCAPED_SIZE],const char *name)
{
    for (unsigned i=0;i<32 && name[i];i++) {
        const char *entity=NULL;
        switch (name[i]) {
            case '&': entity="&amp;"; break;
            case '<': entity="&lt;"; break;
            case '>': entity="&gt;"; break;
            case '"': entity="&quot;"; break;
            case 39: entity="&#39;"; break;
            default: *out++=name[i]; break;
        }
        if (entity) {
            size_t len=strlen(entity);
            memcpy(out,entity,len);
            out+=len;
        }
    }
    *out=0;
}
#endif
