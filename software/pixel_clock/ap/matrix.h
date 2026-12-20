#ifndef PIXEL_CLOCK_MATRIX_H
#define PIXEL_CLOCK_MATRIX_H

#include <stdint.h>

#define MATRIX_WIDTH 32u
#define MATRIX_HEIGHT 8u
#define MATRIX_COUNT (MATRIX_WIDTH * MATRIX_HEIGHT)
#define MATRIX_MAX_LEVEL 8u
/* Sum of emitted channel codes, not a measurement of supply current. */
#define MATRIX_BUDGET 384u

typedef enum {
    COLUMN_SNAKE, ROW_SNAKE, COLUMN_STRAIGHT, ROW_STRAIGHT
} matrix_layout;

typedef struct { uint8_t r, g, b; } pixel_rgb;
typedef struct {
    pixel_rgb pixels[MATRIX_COUNT];  /* physical order, zero based from DIN */
    matrix_layout layout;
    unsigned brightness;            /* 0..100 percent of the limited values */
    unsigned hide_colon;            /* reserve the same budget in both phases */
} matrix_t;

static inline unsigned matrix_index(matrix_layout layout, unsigned x, unsigned y)
{
    if (x >= MATRIX_WIDTH || y >= MATRIX_HEIGHT) return MATRIX_COUNT;
    switch (layout) {
    case COLUMN_SNAKE:
        return x * MATRIX_HEIGHT + ((x & 1u) ? MATRIX_HEIGHT - 1u - y : y);
    case ROW_SNAKE:
        return y * MATRIX_WIDTH + ((y & 1u) ? MATRIX_WIDTH - 1u - x : x);
    case COLUMN_STRAIGHT: return x * MATRIX_HEIGHT + y;
    case ROW_STRAIGHT: return y * MATRIX_WIDTH + x;
    default: return MATRIX_COUNT;
    }
}

static inline void matrix_clear(matrix_t *m)
{
    m->hide_colon=0;
    for (unsigned i=0; i<MATRIX_COUNT; ++i) m->pixels[i]=(pixel_rgb){0,0,0};
}

static inline unsigned matrix_limit(unsigned v)
{
    return v > MATRIX_MAX_LEVEL ? MATRIX_MAX_LEVEL : v;
}

static inline void matrix_set_led(matrix_t *m, unsigned i, unsigned r, unsigned g, unsigned b)
{
    if (i < MATRIX_COUNT)
        m->pixels[i]=(pixel_rgb){matrix_limit(r),matrix_limit(g),matrix_limit(b)};
}

static inline void set_pixel(matrix_t *m, unsigned x, unsigned y, unsigned r, unsigned g, unsigned b)
{
    matrix_set_led(m,matrix_index(m->layout,x,y),r,g,b);
}

/* Every occurrence of a source colour must map to the same GRB word.
 * Quantize channels independently of neighbouring pixels. Keep weak
 * channels visible and preserve orange / blue-cyan at the lowest step. */
static inline unsigned matrix_component(unsigned v,unsigned percent)
{
    if (!v || !percent) return 0;
    unsigned level=(matrix_limit(v)*percent+50u)/100u;
    return level ? level : 1u;
}

static inline uint32_t matrix_colour(pixel_rgb p,unsigned percent)
{
    unsigned r=matrix_component(p.r,percent);
    unsigned g=matrix_component(p.g,percent);
    unsigned b=matrix_component(p.b,percent);
    if (g==1u && r==1u && p.r>=2u*p.g) r=2u;
    if (g==1u && b==1u && p.b>=2u*p.g) b=2u;
    return (g<<24)|(r<<16)|(b<<8);
}

static inline unsigned matrix_cost(uint32_t w)
{
    return (w>>24)+((w>>16)&255u)+((w>>8)&255u);
}

static inline void matrix_encode(const matrix_t *m, uint32_t out[MATRIX_COUNT])
{
    unsigned percent=m->brightness>100u ? 100u : m->brightness;
    unsigned total;
    /* Try the requested level, then the lower KEY3 steps. Always
     * include the colon in this decision, even on its dark phase. */
    for (;;) {
        total=0;
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            out[i]=matrix_colour(m->pixels[i],percent);
            total+=matrix_cost(out[i]);
        }
        if (total<=MATRIX_BUDGET || percent<=1u) break;
        percent=percent>25u ? ((percent-1u)/25u)*25u : 1u;
    }
    /* Only synthetic/dense input exceeds the budget at minimum level.
     * Drop complete pixels there, never individual colour channels.
     * Clock, date, setup and network indicators fit without this path.
     * The web drawing palette has its own encoder. */
    if (total>MATRIX_BUDGET) {
        unsigned credit=0;
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            unsigned cost=matrix_cost(out[i]);
            credit+=cost*MATRIX_BUDGET;
            if (credit>=cost*total) credit-=cost*total;
            else out[i]=0;
        }
    }
    /* Blank only after quantization. Omitting the dots before scaling would
     * change the budget and channel carries of unrelated digit pixels. */
    if (m->hide_colon) {
        for (unsigned x=15;x<=16;x++) {
            for (unsigned y=2;y<=4;y+=2) {
                unsigned i=matrix_index(m->layout,x,y);
                if (i<MATRIX_COUNT) out[i]=0;
            }
        }
    }
}

/* The classic glyphs use five columns, with bit 0 at the top. */
typedef enum { FONT_CLASSIC, FONT_WIDE, FONT_COUNT } clock_font;

static inline void matrix_digit(matrix_t *m, unsigned x, unsigned n)
{
    static const uint8_t glyph[10][5]={
        {0x3e,0x41,0x41,0x41,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
        {0x62,0x51,0x49,0x49,0x46}, {0x22,0x41,0x49,0x49,0x36},
        {0x18,0x14,0x12,0x7f,0x10}, {0x2f,0x49,0x49,0x49,0x31},
        {0x3e,0x49,0x49,0x49,0x32}, {0x01,0x61,0x11,0x09,0x07},
        {0x36,0x49,0x49,0x49,0x36}, {0x26,0x49,0x49,0x49,0x3e}
    };
    if (n>=10 || x>MATRIX_WIDTH-5u) return;
    for (unsigned c=0; c<5; ++c)
        for (unsigned y=0; y<7; ++y)
            if (glyph[n][c] & (1u<<y)) set_pixel(m,x+c,y,0,2,4);
}

/* Each row of the 3x5 master occupies its low three bits.
 * Widen each logical pixel to two LEDs, leaving air above and below. */
static inline void matrix_wide_digit(matrix_t *m, unsigned x, unsigned n)
{
    static const uint8_t rows[10][5]={
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7},
        {5,5,7,1,1}, {7,4,7,1,7}, {7,4,7,5,7}, {7,1,2,2,2},
        {7,5,7,5,7}, {7,5,7,1,7}
    };
    if (n>=10 || x>MATRIX_WIDTH-6u) return;
    for (unsigned y=0;y<5;y++) {
        for (unsigned c=0;c<3;c++) {
            if (rows[n][y] & (4u>>c)) {
                set_pixel(m,x+2*c,1+y,0,2,4);
                set_pixel(m,x+2*c+1,1+y,0,2,4);
            }
        }
    }
}

static inline void matrix_pair(matrix_t *m,unsigned left,unsigned right,clock_font font)
{
    matrix_clear(m);
    if (font==FONT_WIDE) {
        matrix_wide_digit(m,1,left/10);
        matrix_wide_digit(m,8,left%10);
        matrix_wide_digit(m,18,right/10);
        matrix_wide_digit(m,25,right%10);
    } else {
        matrix_digit(m,2,left/10);
        matrix_digit(m,8,left%10);
        matrix_digit(m,19,right/10);
        matrix_digit(m,25,right%10);
    }
}

static inline void matrix_clock(matrix_t *m, unsigned seconds, clock_font font)
{
    matrix_pair(m,(seconds/3600u)%24u,(seconds/60u)%60u,font);
    for (unsigned x=15; x<=16; ++x) {
        set_pixel(m,x,2,4,1,0);
        set_pixel(m,x,4,4,1,0);
    }
    m->hide_colon=seconds & 1u;
}

#endif
