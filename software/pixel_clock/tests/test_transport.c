#define PC_TEST
#define main fw_entry
#include "../ap/ap_main.c"
#undef main

static uint32_t sample;
static unsigned cancels, canvas_exits;
int pc_canvas_start(void){return 0;}
void pc_canvas_clock(void){canvas_exits++;}
int pc_canvas_read(unsigned *r,unsigned *active,pc_drawing *copy){(void)r;(void)active;(void)copy;return 0;}
void pc_cancel_setup(void){cancels++;}
int pc_network_start(void){return 0;}
uint32_t pc_time_sample(void){return sample;}
enum pc_status pc_network_status(void){return PC_JOINING;}

int main(void)
{
    assert(!pc_init());
    key_level=0;
    pc_poll_keys(PC_JOINING,PC_UNSYNCED,0);
    assert(!key_configs);
    pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    assert(key_configs==1 && !cancels); /* already held at entry */
    key_level=1; pc_poll_keys(PC_SETUP,PC_UNSYNCED,0); pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    key_level=0; pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    key_level=1; pc_poll_keys(PC_SETUP,PC_UNSYNCED,0); pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    assert(!cancels); /* bounce */
    key_level=0;
    for(unsigned i=0;i<6;i++) pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    assert(cancels==1);
    key_level=1; pc_poll_keys(PC_SETUP,PC_UNSYNCED,0); pc_poll_keys(PC_SETUP,PC_UNSYNCED,0);
    key_level=0; pc_poll_keys(PC_SYNCED,PC_UNSYNCED,0); pc_poll_keys(PC_SYNCED,PC_UNSYNCED,0);
    assert(cancels==1);
    /* A press started on AP cannot switch the clock font on exit. */
    font_key_level=0;
    for (unsigned i=0;i<4;i++) assert(!pc_poll_keys(PC_SYNCED,45240,0));
    assert(current_font==FONT_CLASSIC);
    for (unsigned cycle=0;cycle<2;cycle++) {
        font_key_level=1;
        for (unsigned i=0;i<2;i++) assert(!pc_poll_keys(PC_SYNCED,45240,0));
        font_key_level=0;
        assert(!pc_poll_keys(PC_SYNCED,45240,0));
        assert(pc_poll_keys(PC_SYNCED,45240,0));
        for (unsigned i=0;i<8;i++) assert(!pc_poll_keys(PC_SYNCED,45240,0));
        assert(current_font==(cycle==0 ? FONT_WIDE : FONT_CLASSIC));
    }
    key_level=1;
    for(unsigned i=0;i<2;i++) pc_poll_keys(PC_SYNCED,45240,1);
    key_level=0;
    for(unsigned i=0;i<4;i++) pc_poll_keys(PC_SYNCED,45240,1);
    assert(canvas_exits==1 && cancels==1);
    pc_timing mode={0};
    int voted=0;
    unsigned dot=matrix_index(panel.layout,31,7);
    pc_render(PC_UNSYNCED,PC_SETUP);
    assert(panel.pixels[matrix_index(COLUMN_SNAKE,10,1)].r==4);
    assert(panel.pixels[matrix_index(COLUMN_SNAKE,17,6)].g==2);
    assert(!panel.pixels[dot].r);
    pc_render(PC_UNSYNCED,PC_OFFLINE);
    assert(!panel.pixels[dot].r&&!panel.pixels[dot].b);
    pc_render(PC_UNSYNCED,PC_JOINING);
    assert(panel.pixels[dot].r==5 && panel.pixels[matrix_index(panel.layout,3,3)].b==4);
    pc_render(PC_UNSYNCED,PC_WAIT_NTP);
    assert(panel.pixels[dot].b==5);
    pc_render(45240,PC_SYNCED);
    assert(!panel.pixels[dot].b && !panel.pixels[dot].r);
    pc_set_brightness(101);
    assert(brightness==100);
    pc_set_brightness(50);
    assert(brightness==50);
    assert(!pc_vote(&voted));
    pending_irq=1;
    assert(!pc_present(&mode,NULL) && frames==1 && !retries && !mask);
    assert(!pending_irq && delivered_irq==1);
    uint32_t clock_frame[MATRIX_COUNT];
    memcpy(clock_frame,wire,sizeof(wire));
    pc_drawing white;
    memset(white.ink,8,sizeof(white.ink));
    assert(!pc_present(&mode,&white));
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(wire[i]==0x01010100u);
    pc_render(45240,PC_SYNCED);
    assert(!pc_present(&mode,NULL));
    assert(!memcmp(clock_frame,wire,sizeof(wire)));
    matrix_clear(&panel);
    assert(!pc_present(&mode,NULL));
    for (unsigned i=0;i<MATRIX_COUNT;i++) assert(wire[i]==0);
    freeze=1;
    assert(pc_present(&mode,NULL)==-10 && !mask);
    freeze=0; slow=1;
    assert(pc_present(&mode,NULL)==-11);
    slow=0;
    sample=1; /* already synchronised, now offline */
    unsigned before=frames;
    assert(pc_display(&mode,&voted)==-25 && !mask && pixels==4);
    assert(panel.brightness==50 && frames>=before+3 && !strcmp(pc_bad_stage,"send"));
    assert(!pc_release(&voted)&&!boost&&requests==releases);
    puts("PASS: KEY1 debounce and AP exit, waiting, offline clock, brightness, uninterrupted frame and fault stop");
}
