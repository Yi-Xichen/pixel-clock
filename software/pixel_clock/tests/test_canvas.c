#include <assert.h>
#include <stdio.h>
#include "../ap/canvas.h"
#include "../ap/http_form.h"

int main(void)
{
    pc_drawing drawing;
    char form[7+MATRIX_COUNT+1]="pixels=";
    memset(form+7,'0',MATRIX_COUNT);
    form[7]='1';
    form[7+31]='4';
    form[7+224]='6';
    form[7+255]='8';
    assert(pc_decode_drawing(form,strlen(form),&drawing));
    matrix_t panel={.layout=COLUMN_SNAKE,.brightness=100};
    pc_render_drawing(&panel,&drawing);
    uint32_t wire[MATRIX_COUNT];
    matrix_encode(&panel,wire);
    assert(wire[0]==0x00080000u);   /* upper left: red */
    assert(wire[255]==0x07000100u); /* upper right: green */
    assert(wire[7]==0x02000800u);   /* lower left: blue */
    assert(wire[248]==0x06060600u); /* lower right: white */
    for(unsigned i=0;i<MATRIX_COUNT;i++)
        if(i!=0 && i!=7 && i!=248 && i!=255) assert(!wire[i]);
    assert(!pc_decode_drawing(form,strlen(form)-1,&drawing));
    form[7+255]='9';
    assert(!pc_decode_drawing(form,strlen(form),&drawing));
    char headers[]="POST /draw HTTP/1.1\r\nHost: 192.168.1.42\r\nOrigin: http://192.168.1.42\r\n"
                   "Content-Length: 263\r\nContent-Type: application/x-www-form-urlencoded\r\n\r\n";
    assert(pc_http_form_headers(headers,"192.168.1.42","POST /draw HTTP/1.1",263)==263);
    puts("PASS: four drawing corners, palette, complete frames and LAN form");
}
