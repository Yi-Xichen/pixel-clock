#include <assert.h>
#include <stdio.h>
#include "../ap/canvas.h"
#include "../ap/http_form.h"

static void check_solid_colors(void)
{
    static const uint32_t expected[]={
        0,0x00010000u,0x01020000u,0x01010000u,0x01000000u,
        0x01000100u,0x00000100u,0x00010100u,0x01010100u
    };
    matrix_t panel={.layout=COLUMN_SNAKE,.brightness=100};
    pc_drawing d;
    uint32_t wire[MATRIX_COUNT];
    assert(PC_INK_COUNT==sizeof(expected)/sizeof(expected[0]));
    for (unsigned ink=0;ink<PC_INK_COUNT;ink++) {
        memset(d.ink,ink,sizeof(d.ink));
        pc_encode_drawing(&panel,&d,wire);
        for (unsigned i=0;i<MATRIX_COUNT;i++) assert(wire[i]==expected[ink]);
    }
    panel.brightness=0;
    pc_encode_drawing(&panel,&d,wire);
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(!wire[i]);
    panel.brightness=100;
    panel.layout=(matrix_layout)99;
    memset(wire,0xff,sizeof(wire));
    pc_encode_drawing(&panel,&d,wire);
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(!wire[i]);
    panel.layout=COLUMN_SNAKE;
    d.ink[0]=PC_INK_COUNT;
    memset(wire,0xff,sizeof(wire));
    pc_encode_drawing(&panel,&d,wire);
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(!wire[i]);
}

static void check_mixed_colors(void)
{
    matrix_t panel={.layout=COLUMN_SNAKE,.brightness=100};
    pc_drawing d;
    uint32_t wire[MATRIX_COUNT];
    for (unsigned size=1;size<=MATRIX_COUNT;size++) {
        memset(d.ink,0,sizeof(d.ink));
        for (unsigned i=0;i<size;i++) d.ink[i]=1+i%8;
        pc_encode_drawing(&panel,&d,wire);
        uint32_t seen[PC_INK_COUNT]={0};
        unsigned sum=0, minimum=0;
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            unsigned ink=d.ink[i];
            unsigned index=matrix_index(panel.layout,i%32,i/32);
            uint32_t code=wire[index];
            if (!ink) { assert(!code); continue; }
            assert(code && (!seen[ink] || code==seen[ink]));
            seen[ink]=code;
            pixel_rgb low=pc_inks[ink].minimum;
            minimum+=low.r+low.g+low.b;
            sum+=(code>>24)+((code>>16)&255)+((code>>8)&255);
        }
        assert(sum<=PC_CANVAS_MAX_SUM);
        assert(sum<=MATRIX_BUDGET || sum==minimum);
    }
}

int main(void)
{
    check_solid_colors();
    check_mixed_colors();
    pc_drawing drawing;
    char form[7+MATRIX_COUNT+1]="pixels=";
    memset(form+7,'0',MATRIX_COUNT);
    form[7]='1';
    form[7+31]='4';
    form[7+224]='6';
    form[7+255]='8';
    assert(pc_decode_drawing(form,strlen(form),&drawing));
    matrix_t panel={.layout=COLUMN_SNAKE,.brightness=100};
    uint32_t wire[MATRIX_COUNT];
    pc_encode_drawing(&panel,&drawing,wire);
    assert(wire[0]==0x00080000u);   /* upper left: red */
    assert(wire[255]==0x08000000u); /* upper right: green */
    assert(wire[7]==0x00000800u);   /* lower left: blue */
    assert(wire[248]==0x06060600u); /* lower right: white */
    for(unsigned i=0;i<MATRIX_COUNT;i++)
        if(i!=0 && i!=7 && i!=248 && i!=255) assert(!wire[i]);
    assert(!pc_decode_drawing(form,strlen(form)-1,&drawing));
    form[7+255]='9';
    assert(!pc_decode_drawing(form,strlen(form),&drawing));
    char headers[]="POST /draw HTTP/1.1\r\nHost: 192.168.1.42\r\nOrigin: http://192.168.1.42\r\n"
                   "Content-Length: 263\r\nContent-Type: application/x-www-form-urlencoded\r\n\r\n";
    assert(pc_http_form_headers(headers,"192.168.1.42","POST /draw HTTP/1.1",263)==263);
    puts("PASS: solid fills, mixed colors, four drawing corners, palette, complete frames and LAN form");
}
