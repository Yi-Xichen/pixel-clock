#pragma once
#include "matrix.h"
#include <string.h>

/* Row-major, one palette index per LED. Zero is the eraser. */
typedef struct { uint8_t ink[MATRIX_COUNT]; } pc_drawing;
static const pixel_rgb pc_inks[]={
    {0,0,0},{8,0,0},{8,3,0},{6,6,0},{0,7,1},
    {0,6,6},{0,2,8},{6,0,8},{6,6,6}
};

static inline int pc_decode_drawing(const char *body,size_t n,pc_drawing *out)
{
    if (n!=7+MATRIX_COUNT || memcmp(body,"pixels=",7)) return 0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        unsigned ink=(unsigned char)body[7+i]-'0';
        if (ink>=sizeof(pc_inks)/sizeof(pc_inks[0])) return 0;
        out->ink[i]=(uint8_t)ink;
    }
    return 1;
}

static inline void pc_render_drawing(matrix_t *panel,const pc_drawing *drawing)
{
    for (unsigned y=0;y<MATRIX_HEIGHT;y++) {
        for (unsigned x=0;x<MATRIX_WIDTH;x++) {
            pixel_rgb c=pc_inks[drawing->ink[y*MATRIX_WIDTH+x]];
            set_pixel(panel,x,y,c.r,c.g,c.b);
        }
    }
}

int pc_canvas_start(void);
void pc_canvas_address(uint32_t address);
void pc_canvas_clock(void);
int pc_canvas_read(unsigned *revision,int *drawing,pc_drawing *copy);
