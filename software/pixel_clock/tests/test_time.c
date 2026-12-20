#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../ap/clock_time.h"

int main(void)
{
    uint8_t req[48], resp[48]={0};
    const uint64_t sent=500000, received=sent+100000;
    assert(pc_local_seconds(0,sent)==PC_UNSYNCED);
    pc_ntp_request(req,sent);
    assert(req[0]==0x23);
    resp[0]=0x24;
    resp[1]=2;
    memcpy(resp+24,req+40,8);
    /* UTC 15:59:59.500 plus 50 ms, 450 ms to local midnight. */
    uint32_t t=3976214400u+16u*3600u-1u;
    pc_put32(resp+40,t);
    pc_put32(resp+44,0x80000000u);
    uint64_t sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(sample && pc_local_seconds(sample,received)==86399);
    assert(pc_local_seconds(sample,received+449999)==86399);
    assert(pc_local_seconds(sample,received+450000)==0);
    assert(pc_local_seconds(sample,received+450000+7ULL*86400000000ULL+61000000u)==61);
    assert(!pc_ntp_sample(resp,-1,req,sent,received));
    assert(!pc_ntp_sample(resp,47,req,sent,received));
    assert(!pc_ntp_sample(resp,48,req,sent,sent+3100000));
    assert(!pc_ntp_sample(resp,48,req,received,sent));
    resp[24]^=1;
    assert(!pc_ntp_sample(resp,48,req,sent,received));
    resp[24]^=1;
    const uint8_t invalid[]={0x23,0x14,0xe4,0x25};
    for(unsigned i=0;i<sizeof(invalid);++i){
        resp[0]=invalid[i];
        assert(!pc_ntp_sample(resp,48,req,sent,received));
    }
    resp[0]=0x24;
    resp[1]=0; assert(!pc_ntp_sample(resp,48,req,sent,received));
    resp[1]=16; assert(!pc_ntp_sample(resp,48,req,sent,received));
    resp[1]=1;
    memset(resp+40,0,8);
    assert(!pc_ntp_sample(resp,48,req,sent,received));
    pc_put32(resp+40,1);
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_local_seconds(sample,received)==((1ULL<<32)+1+8*3600)%86400);
    assert(!pc_month_day(0,received));
    pc_put32(resp+40,4007721599u); /* 2026-12-31 UTC 15:59:59 */
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_month_day(sample,received)==1231);
    assert(pc_month_day(sample,received+950000)==101);
    pc_put32(resp+40,4044355199u); /* 2028-02-28 UTC 15:59:59 */
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_month_day(sample,received)==228);
    assert(pc_month_day(sample,received+950000)==229);
    pc_put32(resp+40,4044441599u); /* 2028-02-29 UTC 15:59:59 */
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_month_day(sample,received)==229);
    assert(pc_month_day(sample,received+950000)==301);
    pc_put32(resp+40,34303u); /* 2036-02-07 UTC 15:59:59 */
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_month_day(sample,received)==207);
    assert(pc_month_day(sample,received+950000)==208);
    pc_put32(resp+40,2021535103u); /* 2100-02-28 UTC 15:59:59 */
    sample=pc_ntp_sample(resp,48,req,sent,received);
    assert(pc_month_day(sample,received)==228);
    assert(pc_month_day(sample,received+950000)==301);
    puts("PASS: NTP validation, UTC+8 midnight, offline week and 2036 era");
}
