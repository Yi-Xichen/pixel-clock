#define PC_TEST
#define main fw_entry
#include "../ap/ap_main.c"
#undef main

static uint32_t sample;
static unsigned cancels;
void pc_cancel_setup(void){cancels++;}
int pc_network_start(void){return 0;}
uint32_t pc_time_sample(void){return sample;}
enum pc_status pc_network_status(void){return PC_JOINING;}

int main(void)
{
    assert(!pc_init());
    key_level=0;
    pc_poll_key1(PC_JOINING);
    assert(!key_configs);
    pc_poll_key1(PC_SETUP);
    pc_poll_key1(PC_SETUP);
    assert(key_configs==1 && !cancels); /* already held at entry */
    key_level=1; pc_poll_key1(PC_SETUP);
    key_level=0; pc_poll_key1(PC_SETUP);
    key_level=1; pc_poll_key1(PC_SETUP);
    assert(!cancels); /* bounce */
    key_level=0;
    for(unsigned i=0;i<6;i++) pc_poll_key1(PC_SETUP);
    assert(cancels==1);
    key_level=1; pc_poll_key1(PC_SETUP);
    key_level=0; pc_poll_key1(PC_SYNCED); pc_poll_key1(PC_SYNCED);
    assert(cancels==1);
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
    overruns=1;
    assert(!pc_present(&mode) && frames==1 && retries==1 && !mask);
    overruns=5;
    assert(pc_present(&mode)==-15 && frames==1 && !mask);
    freeze=1;
    assert(pc_present(&mode)==-10 && !mask);
    freeze=0; slow=1;
    assert(pc_present(&mode)==-11);
    slow=0;
    sample=1; /* already synchronised, now offline */
    unsigned before=frames;
    assert(pc_display(&mode,&voted)==-25 && !mask && pixels==4);
    assert(panel.brightness==50 && frames>=before+3 && !strcmp(pc_bad_stage,"send"));
    assert(!pc_release(&voted)&&!boost&&requests==releases);
    puts("PASS: KEY1 debounce and AP exit, waiting, offline clock, brightness, frame retries and fault stop");
}
