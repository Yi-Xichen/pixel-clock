#pragma once
#include "canvas.h"

#define PC_LOOP_FRAMES 16u
#define PC_MAX_FORM (6u+PC_LOOP_FRAMES*MATRIX_COUNT)

/* Borrow the request buffer until publish() copies a validated clip.
 * Only the web worker writes the request, never the display thread. */
typedef struct {
    const char *pixels;
    unsigned period_us,ceiling;
} pc_clip;

typedef struct {
    pc_drawing frames[PC_LOOP_FRAMES];
    uint64_t started_us;
    unsigned period_us,ceiling,revision,frame,preset,paused,intro;
} pc_player;

static inline int pc_parse_clip(const char *body,size_t n,pc_clip *clip)
{
    pc_drawing tmp;
    unsigned ceiling=100;
    if (n==7+MATRIX_COUNT && pc_decode_drawing(body,n,&tmp)) {
        *clip=(pc_clip){body+7,0,ceiling};
        return 1;
    }
    if (n!=PC_MAX_FORM || memcmp(body,"loop=",5) || body[5]<'1' || body[5]>'3')
        return 0;

    /* Find one scale that works even on the busiest frame. */
    const char *pixels=body+6;
    uint32_t palette[PC_INK_COUNT];
    for (unsigned i=0;i<PC_LOOP_FRAMES;i++) {
        for (unsigned j=0;j<MATRIX_COUNT;j++) {
            unsigned ink=(unsigned char)pixels[i*MATRIX_COUNT+j]-'0';
            if (ink>=PC_INK_COUNT) return 0;
            tmp.ink[j]=(uint8_t)ink;
        }
        ceiling=pc_frame_palette(&tmp,ceiling,palette);
        if (!ceiling) return 0;
    }
    static const unsigned periods[]={250000,160000,125000};
    *clip=(pc_clip){pixels,periods[body[5]-'1'],ceiling};
    return 1;
}

/* Caller holds the canvas mutex. A zero ceiling selects clock mode. */
static inline void pc_player_start(pc_player *p,const pc_clip *clip,uint64_t now)
{
    p->preset=p->paused=p->intro=0;
    p->frame=0;
    p->started_us=now;
    p->revision++;
    p->period_us=clip ? clip->period_us : 0;
    p->ceiling=clip ? clip->ceiling : 0;
    if (!clip) return;
    unsigned count=p->period_us ? PC_LOOP_FRAMES : 1;
    for (unsigned i=0;i<count;i++)
        for (unsigned j=0;j<MATRIX_COUNT;j++)
            p->frames[i].ink[j]=(uint8_t)(clip->pixels[i*MATRIX_COUNT+j]-'0');
}

static inline int pc_player_read(pc_player *p,uint64_t now,unsigned *seen,
                                 unsigned *ceiling,pc_drawing *copy)
{
    if (p->intro && now>=p->started_us &&
        now-p->started_us>=(uint64_t)p->period_us*PC_LOOP_FRAMES)
        pc_player_start(p,NULL,now);
    /* RTC phase skips late frames instead of sending a burst to catch up. */
    unsigned frame=p->paused ? p->frame : p->period_us ?
        (unsigned)(((now-p->started_us)/p->period_us)%PC_LOOP_FRAMES) : 0;
    if (*seen==p->revision && p->frame==frame) return 0;
    p->frame=frame;
    *seen=p->revision;
    *ceiling=p->ceiling;
    if (*ceiling) *copy=p->frames[frame];
    return 1;
}

static inline void pc_player_pause(pc_player *p,uint64_t now)
{
    if (!p->period_us || p->intro) return;
    if (p->paused) p->started_us=now-(uint64_t)p->frame*p->period_us;
    p->paused=!p->paused;
}
