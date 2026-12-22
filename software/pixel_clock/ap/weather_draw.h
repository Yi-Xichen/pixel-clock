#pragma once
#include "weather.h"

/* Missing or expired data: a question mark and two dashes, never a fake 0°C. */
static inline void wx_placeholder(matrix_t *m)
{
    static const uint8_t question[]={2,1,0x51,9,6};
    matrix_clear(m);
    for (unsigned x=0;x<5;x++)
        for (unsigned y=0;y<7;y++)
            if (question[x]&(1u<<y)) set_pixel(m,2+x,y,4,2,0);
    for (unsigned x=0;x<4;x++) {
        set_pixel(m,12+x,3,0,2,4);
        set_pixel(m,19+x,3,0,2,4);
    }
}

/* Seven rows plus a bottom status pixel. All output goes through matrix_encode. */
static inline void wx_draw(matrix_t *m,const wx_sample *w,unsigned frame,unsigned quality)
{
    matrix_clear(m);
    unsigned c=w->code, f=frame%4;
    unsigned v=(unsigned)(w->degrees<0 ? -w->degrees : w->degrees);
    if (v>=10) matrix_digit(m,12,v/10);
    matrix_digit(m,18,v%10);
    if (w->degrees<0) {
        unsigned x=v>=10 ? 8 : 14;
        for (unsigned i=0;i<3;i++) set_pixel(m,x+i,3,0,2,4);
    }
    static const uint8_t unit[]={3,3,0,0x3e,0x41,0x41,0x41,0x22};
    for (unsigned x=0;x<8;x++)
        for (unsigned y=0;y<7;y++)
            if (unit[x]&(1u<<y)) set_pixel(m,24+x,y,0,2,4);
    if (c<=1) {
        static const uint8_t sun[]={0x08,0x22,0x1c,0x5d,0x1c,0x22,0x08};
        static const uint8_t moon[]={0x1c,0x3e,0x7f,0x63,0x61,0x30,0x10};
        for (unsigned x=0;x<7;x++)
            for (unsigned y=0;y<7;y++) {
                if (w->day && (sun[x]&(1u<<y))) {
                    int core=x>=2 && x<=4 && y>=2 && y<=4;
                    if (core || ((x+y+f/2)&1)) set_pixel(m,x,y,4,core?2:1,0);
                } else if (!w->day && (moon[x]&(1u<<y))) set_pixel(m,x,y,2,2,3);
            }
        if (!w->day) set_pixel(m,5,1,0,f<2?2:1,f<2?4:1);
    } else if (c==45 || c==48) {
        for (unsigned y=1;y<=5;y+=2)
            for (unsigned x=0;x<6;x++) set_pixel(m,x+((y/2+f/2)&1),y,1,2,2);
    } else {
        static const uint8_t cloud[]={12,14,15,15,14,12,8};
        unsigned shift=c<=3 ? f/2 : 0;
        for (unsigned x=0;x<7;x++)
            for (unsigned y=0;y<4;y++)
                if (cloud[x]&(1u<<y)) set_pixel(m,x+shift,y+(c<=3?2:0),2,2,3);
        if (c==2) for (unsigned x=1;x<4;x++) set_pixel(m,x,1,4,2,0);
        if (c>=95) {
            set_pixel(m,4,4,4,2,0);
            set_pixel(m,3,5,4,2,0);
            if (f<2) { set_pixel(m,4,5,4,2,0); set_pixel(m,3,6,4,2,0); }
        } else if (c>3) {
            int snow=(c>=71 && c<=77) || c==85 || c==86;
            for (unsigned i=0;i<3;i++) {
                unsigned y=4+(i*3+f)%4;
                if (snow) set_pixel(m,2*i+1+(y&1),y,2,2,3);
                else set_pixel(m,2*i+1,y,0,1,4);
            }
        }
    }
    if (quality==2) set_pixel(m,31,7,4,1,0);
}
