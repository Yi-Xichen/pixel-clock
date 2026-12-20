#include <assert.h>
#include <stdio.h>
#include "../ap/gallery.h"
#include "../ap/http_form.h"

int main(void)
{
    static pc_player player;
    static char body[PC_MAX_FORM+1]="loop=2";
    unsigned seen=0,level=0;
    pc_drawing frame;
    pc_clip clip;
    assert(!pc_player_read(&player,0,&seen,&level,&frame));
    char headers[256];
    snprintf(headers,sizeof(headers),"POST /draw HTTP/1.1\r\nHost: 192.168.1.42\r\n"
             "Origin: http://192.168.1.42\r\nContent-Type: application/x-www-form-urlencoded\r\n"
             "Content-Length: %u\r\n\r\n",PC_MAX_FORM);
    assert(pc_http_form_headers(headers,"192.168.1.42","POST /draw HTTP/1.1",PC_MAX_FORM)==PC_MAX_FORM);

    memset(body+6,'0',PC_MAX_FORM-6);
    for (unsigned i=0;i<PC_LOOP_FRAMES;i++) body[6+i*MATRIX_COUNT+i]='4';
    memset(body+6+15*MATRIX_COUNT,'8',MATRIX_COUNT);
    assert(!pc_parse_clip(body,PC_MAX_FORM-1,&clip));
    assert(!pc_parse_clip(body,PC_MAX_FORM+1,&clip));
    body[5]='4';
    assert(!pc_parse_clip(body,PC_MAX_FORM,&clip));
    body[5]='2';
    body[PC_MAX_FORM-1]='9';
    assert(!pc_parse_clip(body,PC_MAX_FORM,&clip));
    body[PC_MAX_FORM-1]='8';
    const unsigned periods[]={250000,160000,125000};
    for (unsigned i=0;i<3;i++) {
        body[5]=(char)('1'+i);
        assert(pc_parse_clip(body,PC_MAX_FORM,&clip));
        assert(clip.period_us==periods[i] && clip.ceiling==1);
    }
    uint64_t start=UINT64_C(4294967000);
    unsigned tick=clip.period_us;
    pc_player_start(&player,&clip,start);
    memset(body,'0',PC_MAX_FORM); /* the next HTTP request can reuse the buffer */
    assert(pc_player_read(&player,start,&seen,&level,&frame));
    assert(level==1 && frame.ink[0]==4);
    assert(!pc_player_read(&player,start+tick-1,&seen,&level,&frame));
    assert(pc_player_read(&player,start+tick,&seen,&level,&frame) && frame.ink[1]==4);
    assert(pc_player_read(&player,start+15*tick,&seen,&level,&frame));
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(frame.ink[i]==8);
    assert(pc_player_read(&player,start+16*tick,&seen,&level,&frame) && frame.ink[0]==4);
    assert(pc_player_read(&player,start+21*tick,&seen,&level,&frame) && frame.ink[5]==4);
    memcpy(body,"pixels=6",8);
    assert(pc_parse_clip(body,7+MATRIX_COUNT,&clip));
    pc_player_start(&player,&clip,start+22*tick);
    assert(pc_player_read(&player,start+22*tick,&seen,&level,&frame));
    assert(level==100 && frame.ink[0]==6 && frame.ink[5]==0);
    assert(!pc_player_read(&player,start+99*tick,&seen,&level,&frame));
    pc_player_start(&player,NULL,start+100*tick);
    assert(pc_player_read(&player,start+100*tick,&seen,&level,&frame) && !level);
    assert(!pc_player_read(&player,start+101*tick,&seen,&level,&frame));
    /* The diagnostic clip keeps the same four corners on every frame. */
    start+=102*tick;
    memcpy(body,"loop=3",6);
    memset(body+6,'0',PC_MAX_FORM-6);
    for (unsigned i=0;i<PC_LOOP_FRAMES;i++) {
        char *f=body+6+i*MATRIX_COUNT;
        f[0]=f[31]=f[224]=f[255]='4';
    }
    assert(pc_parse_clip(body,PC_MAX_FORM,&clip) && clip.period_us==125000);
    pc_player_start(&player,&clip,start);
    for (unsigned i=0;i<32;i++) {
        assert(pc_player_read(&player,start+i*tick,&seen,&level,&frame));
        for (unsigned j=0;j<MATRIX_COUNT;j++)
            assert(frame.ink[j]==((j==0 || j==31 || j==224 || j==255) ? 4 : 0));
    }
    pc_player_pause(&player,start+31*tick);
    for (unsigned i=32;i<64;i++)
        assert(!pc_player_read(&player,start+i*tick,&seen,&level,&frame));
    pc_player_pause(&player,start+64*tick);
    assert(pc_player_read(&player,start+65*tick,&seen,&level,&frame));
    pc_art a;
    memset(body,'8',MATRIX_COUNT);
    assert(pc_pack_art(&a,body));
    for (unsigned id=1;id<=PC_INTRO_MAX;id++) {
        pc_play_intro(&player,id,pc_default_effect(id),&a,start);
        assert(player.intro==id && player.period_us==160000 && player.ceiling);
        pc_player_pause(&player,start);
        assert(!player.paused);
        for (unsigned t=0;t<16;t++) {
            assert(pc_player_read(&player,start+t*160000u,&seen,&level,&frame));
            assert(level && player.frame==t);
            if (id<=PC_PRESETS) continue;
            for (unsigned i=0;i<MATRIX_COUNT;i++) {
                int x=(int)(i%32);
                int radius=(int)(t+1)*2;
                assert(frame.ink[i]==(x>=16-radius && x<16+radius ? 8 : 0));
            }
        }
        assert(!pc_player_read(&player,start+2559999u,&seen,&level,&frame));
        assert(pc_player_read(&player,start+2560000u,&seen,&level,&frame));
        assert(!level && !player.intro && !player.period_us);
    }
    static pc_player ref;
    for (unsigned e=0;e<PC_EFFECT_COUNT;e++) {
        unsigned count[8]={0};
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            unsigned step=pc_reveal_step(e,i);
            assert(step<8);
            count[step]++;
        }
        if (e==PC_DIRECT) assert(count[0]==MATRIX_COUNT);
        else for (unsigned t=0;t<8;t++)
            assert(e==PC_DIAGONAL ? count[t]>0 : count[t]==32);
        for (unsigned id=1;id<=PC_INTRO_MAX;id++) {
            pc_play_intro(&ref,id,PC_DIRECT,&a,start);
            pc_play_intro(&player,id,e,&a,start);
            assert(player.ceiling==ref.ceiling && player.intro==id);
            for (unsigned t=0;t<PC_LOOP_FRAMES;t++)
                for (unsigned i=0;i<MATRIX_COUNT;i++) {
                    unsigned ink=ref.frames[t].ink[i];
                    if (t<pc_reveal_step(e,i)) ink=0;
                    assert(player.frames[t].ink[i]==ink);
                }
            assert(pc_player_read(&player,start+2560000u,&seen,&level,&frame));
            assert(!player.intro && !level);
        }
    }
    assert(pc_reveal_step(PC_FROM_LEFT,0)==0 && pc_reveal_step(PC_FROM_RIGHT,0)==7);
    assert(pc_reveal_step(PC_FROM_TOP,224)==7 && pc_reveal_step(PC_FROM_BOTTOM,224)==0);
    assert(pc_reveal_step(PC_ALTERNATE,32)==7 && pc_reveal_step(PC_EDGES,16)==7);
    assert(pc_reveal_step(PC_DIAGONAL,255)==7);
    pc_play_intro(&player,3,PC_EFFECT_COUNT,NULL,start);
    assert(!player.intro);
    pc_play_intro(&player,3,PC_SPARKLE,NULL,start);
    pc_load_preset(&player,1,4,start+10);
    pc_player_read(&player,start+4000000u,&seen,&level,&frame);
    assert(!player.intro && player.preset==5 && level);
    puts("PASS: 90 content/effect pairs, centre reveal, manual interruption and return to clock");
    puts("PASS: clip validation, three rates, RTC wrap, late frames, static, clock exit and corner pause/resume");
}
