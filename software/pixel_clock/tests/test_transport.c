#define PC_TEST
#define main fw_entry
#include "../ap/ap_main.c"
#undef main
#include "../ap/gallery.h"

static uint64_t sample,us;
static unsigned cancels,canvas_exits,setup_calls;
static pc_player player;
static pc_view view;
int pc_canvas_start(void){return 0;}
void pc_canvas_clock(void){canvas_exits++;pc_player_start(&player,NULL,us);}
void pc_canvas_preset(unsigned a,unsigned i){pc_load_preset(&player,a,i,us);}
void pc_canvas_pause(void){pc_player_pause(&player,us);}
int pc_canvas_read(pc_view *v){
    v->animated=player.period_us!=0;
    v->preset=player.preset;
    return pc_player_read(&player,us,&v->revision,&v->ceiling,&v->image);
}
void pc_cancel_setup(void){cancels++;}
void pc_request_setup(void){setup_calls++;}
int pc_network_start(void){return 0;}
uint64_t pc_time_sample(void){return sample;}
enum pc_status pc_network_status(void){return PC_JOINING;}

static void poll(enum pc_status status,unsigned count)
{
    while (count--) {
        us+=20000;
        pc_poll_keys(status,&view,us);
        unsigned rev=view.revision;
        pc_canvas_read(&view);
        if (rev!=view.revision) date_mode=rotation=0;
    }
}

static void press(int *pin,unsigned count)
{
    *pin=0; poll(PC_SYNCED,count);
    *pin=1; poll(PC_SYNCED,3);
}

static void click(int *pin)
{
    press(pin,4);
    poll(PC_SYNCED,18);
}

static void twice(int *pin)
{
    press(pin,4); press(pin,4);
    poll(PC_SYNCED,18);
}

static void test_controls(void)
{
    pc_button k={0};
    assert(pc_gesture_read(&k,0,1,0)==PC_KEY_NONE);
    assert(pc_gesture_read(&k,0,1,20000)==PC_KEY_NONE);
    assert(pc_gesture_read(&k,1,1,40000)==PC_KEY_NONE);
    assert(pc_gesture_read(&k,1,1,60000)==PC_KEY_NONE);
    assert(pc_gesture_read(&k,1,1,3059999)==PC_KEY_NONE);
    assert(pc_gesture_read(&k,1,1,3060000)==PC_KEY_HOLD);
    assert(pc_gesture_read(&k,1,1,8000000)==PC_KEY_NONE);
    pc_load_options();
    assert(options.level==3 && !writes);
    key_level=0;
    poll(PC_SETUP,5);
    assert(key_configs==1 && !cancels);
    key_level=1; poll(PC_SETUP,3);
    key_level=0; poll(PC_SETUP,1);
    key_level=1; poll(PC_SETUP,3);
    assert(!cancels);
    key_level=0; poll(PC_SETUP,4);
    key_level=1; poll(PC_SETUP,3);
    assert(cancels==1);
    font_key_level=0;
    poll(PC_SYNCED,180);
    assert(key_configs==3);
    font_key_level=1; poll(PC_SYNCED,20);
    assert(options.font==FONT_CLASSIC);
    click(&key_level);
    assert(date_mode);
    pc_render(0,PC_SYNCED,1231);
    assert(panel.pixels[matrix_index(panel.layout,15,3)].r==4);
    click(&font_key_level);
    assert(options.font==FONT_WIDE);
    twice(&font_key_level);
    assert(options.tint==1 && options.font==FONT_WIDE);
    click(&key_level);
    assert(!date_mode && view.ceiling && !view.animated && view.preset==1);
    for (unsigned i=1;i<=6;i++) {
        click(&font_key_level);
        assert(!view.animated && view.preset==i%6+1);
    }
    twice(&font_key_level);
    assert(rotation==1 && view.preset==1);
    click(&key_level);
    assert(view.animated && !rotation && view.preset==1);
    for (unsigned i=1;i<=6;i++) {
        click(&font_key_level);
        assert(view.animated && view.preset==i%6+1);
    }
    press(&font_key_level,180);
    assert(player.paused && view.preset==1);
    unsigned f=player.frame;
    poll(PC_SYNCED,25);
    assert(player.frame==f);
    press(&font_key_level,180);
    assert(!player.paused && view.preset==1);
    click(&key_level);
    assert(!view.ceiling && !date_mode && canvas_exits==1);
    click(&key_level);
    twice(&key_level);
    assert(!date_mode && !view.ceiling && canvas_exits==2);
    press(&key_level,180);
    assert(setup_calls==1 && !date_mode && canvas_exits==3);
    for (unsigned i=0;i<5;i++) {
        click(&light_key_level);
        assert(brightness==25*(i%4+1));
    }
    press(&light_key_level,175);
    assert(asleep && brightness==25);
    click(&font_key_level);
    assert(options.font==FONT_WIDE);
    press(&light_key_level,175);
    assert(!asleep && brightness==25);
    pc_save_options(save_due-1);
    assert(!writes);
    pc_save_options(save_due);
    assert(writes==1);
    options=(pc_options){1,0,0,3};
    pc_load_options();
    assert(options.tint==1 && options.font==FONT_WIDE && options.level==0 && brightness==25);
    stored[2]=255;
    options=(pc_options){1,0,0,3};
    pc_load_options();
    assert(!options.tint && brightness==100);
}

int main(void)
{
    assert(!pc_init());
    test_controls();
    pc_timing mode={0};
    int voted=0;
    unsigned dot=matrix_index(panel.layout,31,7);
    pc_render(PC_UNSYNCED,PC_SETUP,0);
    assert(panel.pixels[matrix_index(COLUMN_SNAKE,10,1)].r==4);
    assert(panel.pixels[matrix_index(COLUMN_SNAKE,17,6)].g==2);
    assert(!panel.pixels[dot].r);
    pc_render(PC_UNSYNCED,PC_OFFLINE,0);
    assert(!panel.pixels[dot].r&&!panel.pixels[dot].b);
    pc_render(PC_UNSYNCED,PC_JOINING,0);
    assert(panel.pixels[dot].r==5 && panel.pixels[matrix_index(panel.layout,3,3)].b==4);
    pc_render(PC_UNSYNCED,PC_WAIT_NTP,0);
    assert(panel.pixels[dot].b==5);
    pc_render(45240,PC_SYNCED,0);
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
    pc_render(45240,PC_SYNCED,0);
    assert(!pc_present(&mode,NULL));
    assert(!memcmp(clock_frame,wire,sizeof(wire)));
    pc_drawing red={0};
    red.ink[0]=1;
    rotation=1;
    assert(!pc_present(&mode,&red) && wire[0]==0x08000000u);
    rotation=2;
    assert(!pc_present(&mode,&red) && wire[0]==0x00000800u);
    rotation=0;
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
    puts("PASS: three keys, AP, modes, pause, preferences, brightness, uninterrupted frame and fault stop");
}
