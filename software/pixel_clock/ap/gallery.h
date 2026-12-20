#pragma once
#include "playback.h"
#include "presets.h"
#include "art.h"

/* The high nibble stores run length minus one, the low nibble the ink.
 * Decode directly into the same frame store used by the web gallery. */
static inline void pc_load_preset(pc_player *p,unsigned animated,unsigned index,uint64_t now)
{
    index%=PC_PRESETS;
    unsigned id=index+(animated ? PC_PRESETS : 0);
    unsigned count=animated ? PC_LOOP_FRAMES : 1;
    unsigned pos=0;
    pc_player_start(p,NULL,now);
    for (unsigned i=pc_offsets[id];i<pc_offsets[id+1];i++) {
        unsigned run=1+(pc_runs[i]>>4), ink=pc_runs[i]&15;
        if (ink>=PC_INK_COUNT || pos+run>count*MATRIX_COUNT) return;
        while (run--) {
            p->frames[pos/MATRIX_COUNT].ink[pos%MATRIX_COUNT]=(uint8_t)ink;
            pos++;
        }
    }
    if (pos!=count*MATRIX_COUNT) return;
    unsigned scale=100;
    uint32_t palette[PC_INK_COUNT];
    for (unsigned i=0;i<count;i++)
        scale=pc_frame_palette(&p->frames[i],scale,palette);
    p->period_us=animated ? 160000u : 0;
    p->ceiling=scale;
    p->preset=index+1; /* zero is a web submission */
}

#if PC_PRESETS != PC_INTRO_PRESETS
#error "Keep boot IDs stable when changing the preset gallery"
#endif

/* First visible frame in a 32x8 reveal. Once visible a pixel stays
 * visible. Scatter uses a fixed permutation so each step adds 32 pixels. */
static inline unsigned pc_reveal_step(unsigned effect,unsigned i)
{
    unsigned x=i%MATRIX_WIDTH, y=i/MATRIX_WIDTH;
    switch (effect) {
    case PC_CENTRE: return (x<16 ? 15-x : x-16)/2;
    case PC_EDGES: return (x<16 ? x : 31-x)/2;
    case PC_FROM_LEFT: return x/4;
    case PC_FROM_RIGHT: return (31-x)/4;
    case PC_FROM_TOP: return y;
    case PC_FROM_BOTTOM: return 7-y;
    case PC_ALTERNATE: return (y&1 ? 31-x : x)/4;
    case PC_DIAGONAL: return (x+4*y)/8;
    case PC_SPARKLE: {
        unsigned v=((i^(i>>4))*157u)&255u;
        v=((v^(v>>3))*109u)&255u;
        return v>>5;
    }
    default: return 0;
    }
}

/* Mask only the private player frames, after computing the original
 * brightness ceiling. Later frames and normal gallery playback stay intact. */
static inline void pc_play_intro(pc_player *p,unsigned id,unsigned effect,
                                 const pc_art *art,uint64_t now)
{
    if (!id || id>PC_INTRO_MAX || effect>=PC_EFFECT_COUNT) return;
    if (id<=PC_PRESETS) {
        pc_load_preset(p,1,id-1,now);
    } else {
        if (!art || !pc_art_valid(art)) return;
        pc_player_start(p,NULL,now);
        for (unsigned i=0;i<MATRIX_COUNT;i++)
            p->frames[0].ink[i]=(uint8_t)pc_ink_at(art,i);
        for (unsigned t=1;t<PC_LOOP_FRAMES;t++) p->frames[t]=p->frames[0];
        uint32_t palette[PC_INK_COUNT];
        p->ceiling=pc_frame_palette(&p->frames[0],100,palette);
        p->period_us=160000u;
    }
    if (!p->ceiling) return;
    if (effect!=PC_DIRECT) {
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            unsigned step=pc_reveal_step(effect,i);
            for (unsigned t=0;t<step;t++) p->frames[t].ink[i]=0;
        }
    }
    p->intro=id;
}
