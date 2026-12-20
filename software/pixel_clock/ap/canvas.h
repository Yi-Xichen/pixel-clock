#pragma once
#include "matrix.h"
#include <string.h>

/* Row-major, one palette index per LED. Zero is the eraser. */
typedef struct { uint8_t ink[MATRIX_COUNT]; } pc_drawing;
/* Full and minimum visible RGB codes, indexed by the web palette.
 * Orange needs two red units to distinguish it from yellow. */
static const struct {
    pixel_rgb full;
    pixel_rgb minimum;
} pc_inks[]={
    {{0,0,0},{0,0,0}},  /* erase */
    {{8,0,0},{1,0,0}},  /* red */
    {{8,3,0},{2,1,0}},  /* orange */
    {{6,6,0},{1,1,0}},  /* yellow */
    {{0,8,0},{0,1,0}},  /* green */
    {{0,6,6},{0,1,1}},  /* cyan */
    {{0,0,8},{0,0,1}},  /* blue */
    {{6,0,8},{1,0,1}},  /* purple */
    {{6,6,6},{1,1,1}}   /* white */
};
#define PC_INK_COUNT (sizeof(pc_inks)/sizeof(pc_inks[0]))
#define PC_CANVAS_MAX_SUM (3u*MATRIX_COUNT)

static inline int pc_decode_drawing(const char *body,size_t n,pc_drawing *out)
{
    if (n!=7+MATRIX_COUNT || memcmp(body,"pixels=",7)) return 0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        unsigned ink=(unsigned char)body[7+i]-'0';
        if (ink>=PC_INK_COUNT) return 0;
        out->ink[i]=(uint8_t)ink;
    }
    return 1;
}

static inline unsigned pc_ink_level(unsigned full,unsigned minimum,unsigned percent)
{
    if (!percent) return 0;
    unsigned level=matrix_limit(full)*percent/100u;
    return level<minimum ? minimum : level;
}

/* Quantize once per ink so a static drawing has no spatial dithering.
 * Use the largest scale within the normal budget, falling back only to
 * the minimum visible palette if even that exceeds MATRIX_BUDGET. */
static inline unsigned pc_frame_palette(const pc_drawing *drawing,unsigned percent,
                                        uint32_t palette[PC_INK_COUNT])
{
    unsigned counts[PC_INK_COUNT]={0};
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        unsigned ink=drawing->ink[i];
        if (ink>=PC_INK_COUNT) return 0;
        counts[ink]++;
    }

    if (percent>100) percent=100;
    for (;;) {
        unsigned sum=0;
        for (unsigned i=0;i<PC_INK_COUNT;i++) {
            pixel_rgb full=pc_inks[i].full, minimum=pc_inks[i].minimum;
            unsigned r=pc_ink_level(full.r,minimum.r,percent);
            unsigned g=pc_ink_level(full.g,minimum.g,percent);
            unsigned b=pc_ink_level(full.b,minimum.b,percent);
            palette[i]=(g<<24)|(r<<16)|(b<<8);
            sum+=counts[i]*(r+g+b);
        }
        if (sum<=MATRIX_BUDGET || percent<=1) {
            if (sum>PC_CANVAS_MAX_SUM) return 0;
            return percent;
        }
        percent--;
    }
}

static inline void pc_encode_drawing(const matrix_t *panel,const pc_drawing *drawing,
                                    uint32_t out[MATRIX_COUNT])
{
    uint32_t palette[PC_INK_COUNT];
    if (!pc_frame_palette(drawing,panel->brightness,palette)) goto blank;

    for (unsigned y=0;y<MATRIX_HEIGHT;y++) {
        for (unsigned x=0;x<MATRIX_WIDTH;x++) {
            unsigned ink=drawing->ink[y*MATRIX_WIDTH+x];
            unsigned index=matrix_index(panel->layout,x,y);
            if (index>=MATRIX_COUNT) goto blank;
            out[index]=palette[ink];
        }
    }
    return;
blank:
    memset(out,0,MATRIX_COUNT*sizeof(*out));
}

int pc_canvas_start(void);
void pc_canvas_address(uint32_t address);
void pc_canvas_clock(void);
typedef struct {
    unsigned revision,ceiling,animated,preset,paused,intro;
    pc_drawing image;
} pc_view;
int pc_canvas_read(pc_view *view);
void pc_canvas_pause(void);
void pc_canvas_preset(unsigned animated,unsigned index);
