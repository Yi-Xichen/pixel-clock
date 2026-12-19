#include <assert.h>
#include <stdio.h>
#include "../ap/nearby.h"

int main(void)
{
    pc_nearby list={0};
    const char *invalid[]={"",PC_AP_NAME,"x\n","\xc0\x88","\xed\xa0\x80",
        "x\xf4\x90\x80\x80","\xe4\xb8","\xf0\x80\x80\x80",
        "123456789012345678901234567890123"};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++)
        pc_nearby_add(&list,invalid[i],-30);
    assert(!list.count);
    pc_nearby_add(&list,"客厅 Wi-Fi",-81);
    pc_nearby_add(&list,"月亮🌙",-66);
    pc_nearby_add(&list,"客厅 Wi-Fi",-37);
    pc_nearby_add(&list,"客厅 Wi-Fi",-72);
    assert(list.count==2 && !strcmp(list.items[0].ssid,"客厅 Wi-Fi"));
    assert(list.items[0].rssi==-37 && list.items[1].rssi==-66);
    for (int i=0;i<48;i++) {
        char name[33];
        snprintf(name,sizeof(name),"network %d",i);
        pc_nearby_add(&list,name,-98+i);
    }
    assert(list.count==PC_NEARBY_MAX);
    assert(list.items[PC_NEARBY_MAX-1].rssi==-68);
    pc_nearby_add(&list,"network 46",-2);
    assert(list.count==PC_NEARBY_MAX && list.items[0].rssi==-2);
    for (unsigned i=1;i<list.count;i++) assert(list.items[i-1].rssi>=list.items[i].rssi);
    char out[PC_ESCAPED_SIZE],boundary[33];
    pc_escape_name(out,"家&<>'\" ");
    assert(!strcmp(out,"家&amp;&lt;&gt;&#39;&quot; "));
    memset(boundary,'"',32);
    boundary[32]=0;
    assert(pc_name_ok(boundary));
    pc_escape_name(out,boundary);
    assert(strlen(out)==PC_ESCAPED_SIZE-1);
    puts("PASS: nearby network deduplication, top 20, UTF-8, HTML escaping");
}
