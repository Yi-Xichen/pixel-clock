#ifndef PIXEL_CLOCK_TIME_H
#define PIXEL_CLOCK_TIME_H
#include <stdint.h>

#define PC_DAY_MS 86400000u
#define PC_UNSYNCED 86400u
#define PC_ZONE_MS (8u * 3600000u)

/* The published value is (offset + 1) so zero means no valid sample.
 * Keep the whole snapshot in one aligned word across the two AP cores. */
static inline unsigned pc_local_seconds(uint32_t sample, uint64_t rtc_us)
{
    if (!sample) return PC_UNSYNCED;
    uint32_t ms=(uint32_t)((rtc_us/1000u)%PC_DAY_MS);
    return ((ms+sample-1u)%PC_DAY_MS)/1000u;
}

static inline uint32_t pc_read32(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static inline void pc_put32(uint8_t *p, uint32_t value)
{
    for (int i=3;i>=0;--i) { p[i]=(uint8_t)value; value>>=8; }
}

/* Client transmit timestamp is echoed by the server in its originate field.
 * Before the first sync use an approximate epoch plus the RTC for matching. */
static inline void pc_ntp_request(uint8_t packet[48], uint64_t rtc_us)
{
    for (unsigned i=0;i<48;i++) packet[i]=0;
    packet[0]=0x23; /* NTPv4 client */
    pc_put32(packet+40,3976214400u+(uint32_t)(rtc_us/1000000u));
    pc_put32(packet+44,(uint32_t)(((rtc_us%1000000u)<<32)/1000000u));
}

/* SNTP, mode 4. The socket is connected to the selected server on UDP/123.
 * Reject unsynchronised servers, rate-limit replies, stale or slow packets. */
static inline uint32_t pc_ntp_sample(const uint8_t *reply, int len,
                                     const uint8_t request[48],
                                     uint64_t sent, uint64_t received)
{
    if (len<48 || received<sent || received-sent>3000000u) return 0;
    unsigned version=(reply[0]>>3)&7u;
    if ((reply[0]&7u)!=4 || (reply[0]>>6)==3 || version<3 || version>4 ||
        !reply[1] || reply[1]>15) return 0;
    for (unsigned i=0;i<8;i++) if (reply[24+i]!=request[40+i]) return 0;
    uint64_t sec=pc_read32(reply+40);
    uint32_t fraction=pc_read32(reply+44);
    if (!sec && !fraction) return 0;
    /* Unfold NTP era 1 after the 2036 rollover. Midnight is UTC. */
    if (sec<0x80000000u) sec+=1ULL<<32;
    uint32_t ms=(uint32_t)(sec%86400u)*1000u+
                (uint32_t)(((uint64_t)fraction*1000u)>>32);
    ms+=PC_ZONE_MS+(uint32_t)((received-sent)/2000u);
    return 1u+(ms+PC_DAY_MS-(uint32_t)((received/1000u)%PC_DAY_MS))%PC_DAY_MS;
}
#endif
