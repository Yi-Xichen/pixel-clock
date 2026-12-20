#pragma once
#include "canvas.h"

#define PC_ART_SLOTS 3u
#define PC_INTRO_PRESETS 6u
#define PC_INTRO_MAX (PC_INTRO_PRESETS+PC_ART_SLOTS)

/* Stable IDs shared with the web controls and the boot preference. */
enum pc_effect {
    PC_DIRECT, PC_CENTRE, PC_EDGES, PC_FROM_LEFT, PC_FROM_RIGHT,
    PC_FROM_TOP, PC_FROM_BOTTOM, PC_ALTERNATE, PC_DIAGONAL, PC_SPARKLE,
    PC_EFFECT_COUNT
};

static inline unsigned pc_default_effect(unsigned id)
{
    return id>PC_INTRO_PRESETS ? PC_CENTRE : PC_DIRECT;
}

/* Store palette indices, independent of layout and brightness. The all-zero
 * record represents a deleted slot. No frame data goes into the Wi-Fi key. */
typedef struct { uint8_t version,packed[MATRIX_COUNT/2]; } pc_art;

static inline unsigned pc_ink_at(const pc_art *a,unsigned i)
{
    return (a->packed[i/2]>>((i%2)*4))&15u;
}

static inline int pc_art_valid(const pc_art *a)
{
    if (a->version!=1) return 0;
    unsigned lit=0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        unsigned c=pc_ink_at(a,i);
        if (c>=PC_INK_COUNT) return 0;
        lit|=c;
    }
    return lit!=0;
}

static inline int pc_pack_art(pc_art *a,const char *pixels)
{
    memset(a,0,sizeof(*a));
    a->version=1;
    unsigned lit=0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        unsigned c=(unsigned char)pixels[i]-'0';
        if (c>=PC_INK_COUNT) return 0;
        a->packed[i/2]|=(uint8_t)(c<<((i%2)*4));
        lit|=c;
    }
    return lit!=0;
}

static inline int pc_album_json(char *out,size_t size,const pc_art *album)
{
    if (size<3+(MATRIX_COUNT+3)*PC_ART_SLOTS) return 0;
    *out++='[';
    for (unsigned k=0;k<PC_ART_SLOTS;k++) {
        if (k) *out++=',';
        *out++='"';
        if (pc_art_valid(album+k))
            for (unsigned i=0;i<MATRIX_COUNT;i++)
                *out++=(char)('0'+pc_ink_at(album+k,i));
        *out++='"';
    }
    *out++=']';
    *out=0;
    return 1;
}
