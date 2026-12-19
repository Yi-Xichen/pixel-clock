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

/* Carry fractions along each channel to avoid rounding a dense image
 * entirely to black. Each channel total rounds down, preserving the cap. */
static inline uint32_t matrix_scale(unsigned v, unsigned num, unsigned den, unsigned *carry)
{
    unsigned scaled=matrix_limit(v)*num+*carry;
    *carry=scaled%den;
    return scaled/den;
}

/* The sender shifts left, starting at bit 31. Use the smaller of the
 * brightness scale and the whole-frame budget scale. Round down. */
static inline void matrix_encode(const matrix_t *m, uint32_t out[MATRIX_COUNT])
{
    unsigned total=0;
    for (unsigned i=0; i<MATRIX_COUNT; ++i) {
        pixel_rgb p=m->pixels[i];
        total+=matrix_limit(p.r)+matrix_limit(p.g)+matrix_limit(p.b);
    }
    unsigned num=m->brightness > 100 ? 100 : m->brightness;
    unsigned den=100;
    if (total*num > MATRIX_BUDGET*den) {
        num=MATRIX_BUDGET;
        den=total;
    }
    unsigned gr=0, rr=0, br=0;
    for (unsigned i=0; i<MATRIX_COUNT; ++i) {
        pixel_rgb p=m->pixels[i];
        uint32_t g=matrix_scale(p.g,num,den,&gr);
        uint32_t r=matrix_scale(p.r,num,den,&rr);
        uint32_t b=matrix_scale(p.b,num,den,&br);
        out[i]=(g<<24)|(r<<16)|(b<<8);
    }
}

/* Five columns per digit. Bit 0 is the top row. */
typedef enum { FONT_CLASSIC, FONT_SEGMENT, FONT_COUNT } clock_font;

static inline void matrix_digit(matrix_t *m, unsigned x, unsigned n, clock_font font)
{
    static const uint8_t glyph[10][5]={
        {0x3e,0x41,0x41,0x41,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
        {0x62,0x51,0x49,0x49,0x46}, {0x22,0x41,0x49,0x49,0x36},
        {0x18,0x14,0x12,0x7f,0x10}, {0x2f,0x49,0x49,0x49,0x31},
        {0x3e,0x49,0x49,0x49,0x32}, {0x01,0x61,0x11,0x09,0x07},
        {0x36,0x49,0x49,0x49,0x36}, {0x26,0x49,0x49,0x49,0x3e}
    };
    static const uint8_t segment[10][5]={
        {0x36,0x41,0x41,0x41,0x36}, {0x0,0x0,0x0,0x0,0x36},
        {0x30,0x49,0x49,0x49,0x6}, {0x0,0x49,0x49,0x49,0x36},
        {0x6,0x8,0x8,0x8,0x36}, {0x6,0x49,0x49,0x49,0x30},
        {0x36,0x49,0x49,0x49,0x30}, {0x0,0x1,0x1,0x1,0x36},
        {0x36,0x49,0x49,0x49,0x36}, {0x6,0x49,0x49,0x49,0x36}
    };
    if (n>=10 || x>MATRIX_WIDTH-5u) return;
    const uint8_t *columns=(font==FONT_SEGMENT ? segment : glyph)[n];
    for (unsigned c=0; c<5; ++c)
        for (unsigned y=0; y<7; ++y)
            if (columns[c] & (1u<<y)) set_pixel(m,x+c,y,0,2,4);
}

static inline void matrix_clock(matrix_t *m, unsigned seconds, clock_font font)
{
    unsigned h=(seconds/3600u)%24u, minute=(seconds/60u)%60u;
    matrix_clear(m);
    matrix_digit(m,2,h/10,font);
    matrix_digit(m,8,h%10,font);
    matrix_digit(m,19,minute/10,font);
    matrix_digit(m,25,minute%10,font);
    if (!(seconds & 1u)) {
        for (unsigned x=15; x<=16; ++x) {
            set_pixel(m,x,2,4,1,0);
            set_pixel(m,x,4,4,1,0);
        }
    }
}

#endif
