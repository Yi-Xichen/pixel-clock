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

/* A single pass through the existing player, never a blocking delay. For
 * saved art, reveal from the centre then hold the complete picture. */
static inline void pc_play_intro(pc_player *p,unsigned id,const pc_art *art,uint64_t now)
{
    if (!id || id>PC_INTRO_MAX) return;
    if (id<=PC_PRESETS) {
        pc_load_preset(p,1,id-1,now);
    } else {
        if (!art || !pc_art_valid(art)) return;
        pc_player_start(p,NULL,now);
        for (unsigned t=0;t<PC_LOOP_FRAMES;t++) {
            unsigned radius=(t+1)*2;
            for (unsigned i=0;i<MATRIX_COUNT;i++) {
                unsigned x=i%MATRIX_WIDTH;
                unsigned distance=x<16 ? 16-x : x-15;
                p->frames[t].ink[i]=(uint8_t)(distance<=radius ? pc_ink_at(art,i) : 0);
            }
        }
        uint32_t palette[PC_INK_COUNT];
        p->ceiling=pc_frame_palette(&p->frames[PC_LOOP_FRAMES-1],100,palette);
        p->period_us=160000u;
    }
    if (p->ceiling) p->intro=id;
}
