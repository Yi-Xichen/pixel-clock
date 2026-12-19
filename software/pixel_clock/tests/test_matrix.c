#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ap/matrix.h"

static matrix_t panel;
static uint32_t wire[MATRIX_COUNT];

static unsigned check_codes(void)
{
    unsigned sum=0;
    matrix_encode(&panel,wire);
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        assert((wire[i] & 255u)==0);
        for (unsigned shift=8;shift<=24;shift+=8) {
            unsigned level=(wire[i]>>shift)&255u;
            assert(level<=MATRIX_MAX_LEVEL);
            sum+=level;
        }
    }
    assert(sum<=MATRIX_BUDGET);
    return sum;
}

static void check_mapping(void)
{
    assert(MATRIX_COUNT==256);
    for (unsigned layout=COLUMN_SNAKE;layout<=ROW_STRAIGHT;layout++) {
        unsigned seen[MATRIX_COUNT]={0};
        assert(matrix_index(layout,0,0)==0);
        for (unsigned y=0;y<MATRIX_HEIGHT;y++)
            for (unsigned x=0;x<MATRIX_WIDTH;x++) {
                unsigned pos=matrix_index(layout,x,y);
                assert(pos<MATRIX_COUNT && !seen[pos]);
                seen[pos]=1;
            }
        assert(matrix_index(layout,32,0)==MATRIX_COUNT);
        assert(matrix_index(layout,0,8)==MATRIX_COUNT);
    }
    assert(matrix_index(COLUMN_SNAKE,1,7)==8);
    assert(matrix_index(ROW_SNAKE,31,1)==32);
    assert(matrix_index(COLUMN_STRAIGHT,1,0)==8);
    assert(matrix_index(ROW_STRAIGHT,0,1)==32);
}

int main(void)
{
    check_mapping();
    panel.layout=COLUMN_SNAKE;
    panel.brightness=100;
    set_pixel(&panel,32,0,255,255,255);
    set_pixel(&panel,0,8,255,255,255);
    matrix_set_led(&panel,256,255,255,255);
    assert(!check_codes());
    set_pixel(&panel,1,7,255,4,2);
    assert(check_codes()==14 && wire[8]==0x04080200u);
    panel.brightness=50;
    assert(check_codes()==7 && wire[8]==0x02040100u);
    for (unsigned i=0;i<MATRIX_COUNT;i++) matrix_set_led(&panel,i,255,255,255);
    panel.brightness=200;
    assert(check_codes()==MATRIX_BUDGET);
    panel.brightness=0;
    assert(!check_codes());

    panel.brightness=100;
    for (clock_font font=FONT_CLASSIC;font<FONT_COUNT;font++) {
        for (unsigned minute=0;minute<1440;minute++) {
            matrix_clock(&panel,minute*60,font);
            assert(check_codes()>0 && wire[matrix_index(panel.layout,15,2)]!=0);
            matrix_clock(&panel,minute*60+1,font);
            assert(check_codes()>0 && wire[matrix_index(panel.layout,15,2)]==0);
        }
        matrix_clock(&panel,86400,font);
        pixel_rgb midnight[MATRIX_COUNT];
        memcpy(midnight,panel.pixels,sizeof(midnight));
        matrix_clock(&panel,0,font);
        assert(!memcmp(midnight,panel.pixels,sizeof(midnight)));
    }
    matrix_clock(&panel,45240,FONT_CLASSIC);
    pixel_rgb classic[MATRIX_COUNT];
    memcpy(classic,panel.pixels,sizeof(classic));
    matrix_clock(&panel,45240,FONT_WIDE);
    assert(memcmp(classic,panel.pixels,sizeof(classic))!=0);
    for (unsigned digit=0;digit<10;digit++) {
        matrix_clear(&panel);
        matrix_wide_digit(&panel,0,digit);
        unsigned lit=0;
        for (unsigned y=0;y<MATRIX_HEIGHT;y++) {
            for (unsigned x=0;x<MATRIX_WIDTH;x+=2) {
                unsigned a=matrix_index(panel.layout,x,y);
                unsigned b=matrix_index(panel.layout,x+1,y);
                assert(panel.pixels[a].b==panel.pixels[b].b);
                if (panel.pixels[a].b) {
                    assert(x<6 && y>=1 && y<=5);
                    lit++;
                }
            }
        }
        assert(lit>=7);
    }
    puts("PASS: four layouts, bounds, GRB, channel/frame limits, 1440 minutes and midnight");
    return 0;
}
