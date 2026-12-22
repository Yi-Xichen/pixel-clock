#define PC_TEST
#define main fw_entry
#include "../ap/ap_main.c"
#undef main
#include "../ap/gallery.h"

static uint64_t sample,us;
static unsigned cancels,canvas_exits,setup_calls;
static pc_player player;
static pc_view view;
static unsigned loop_index,exercise_vote,initial_requests,initial_frames,paused_frames;
static void check_animation_vote(void)
{
    us=now/1000u;
    if (loop_index==0) {
        initial_requests=requests;
        initial_frames=frames;
        pc_canvas_preset(1,2);
    } else if (loop_index==32) {
        assert(boost && requests==initial_requests+1 && frames>=initial_frames+3);
        paused_frames=frames;
        pc_canvas_pause();
    } else if (loop_index==33) {
        assert(!boost);
    } else if (loop_index==40) {
        assert(frames==paused_frames);
        pc_canvas_pause();
    } else if (loop_index==50) {
        assert(boost && requests==initial_requests+2);
    } else if (loop_index==51) {
        /* The scheduled black frame is latched, even for an animation. */
        assert(!boost && asleep && !panel.brightness);
        for (unsigned i=0;i<MATRIX_COUNT;i++) assert(wire[i]==0);
        paused_frames=frames;
    } else if (loop_index==66) {
        assert(!boost && asleep && frames==paused_frames);
        sample=1+7*3600000u;
    } else if (loop_index==68) {
        assert(boost && !asleep && frames>paused_frames && panel.brightness);
        pc_canvas_clock();
    } else if (loop_index==69) {
        assert(!boost);
    }
}
int pc_canvas_start(void){return 0;}
void pc_canvas_clock(void){canvas_exits++;pc_player_start(&player,NULL,us);}
void pc_canvas_preset(unsigned a,unsigned i){pc_load_preset(&player,a,i,us);}
void pc_canvas_intro(unsigned id,unsigned effect,const pc_art *a){pc_play_intro(&player,id,effect,a,us);}
void pc_cancel_intro(void){if (player.intro) pc_canvas_clock();}
void pc_canvas_pause(void){pc_player_pause(&player,us);}
int pc_canvas_read(pc_view *v){
    if (exercise_vote) { check_animation_vote(); loop_index++; }
    int changed=pc_player_read(&player,us,&v->revision,&v->ceiling,&v->image);
    v->intro=player.intro;
    v->animated=player.period_us!=0;
    v->preset=player.preset;
    v->paused=player.paused;
    return changed;
}
void pc_cancel_setup(void){cancels++;}
void pc_request_setup(void){setup_calls++;}
int pc_network_start(void){return 0;}
int wx_start(void){return 0;}
static int pinned;
void wx_manual(int active){pinned=active;}
static wx_state test_weather;
void wx_read(wx_state *out){*out=test_weather;}
int wx_save(const char *wire_value){return wx_parse_city(wire_value,&test_weather.city);}
uint64_t pc_time_sample(void){return sample;}
enum pc_status pc_network_status(void){return PC_JOINING;}

static pc_state latest;
static unsigned reports;
pc_command pc_web_take(void)
{
    /* Return from the gallery, then jump the simulated RTC through two
     * weather intervals. The network mock is offline, so mark cached data. */
    if (exercise_vote && loop_index==72) {
        sample=1+(2208988800ULL+28800+1797774300u)*1000;
        return pc_parse_command("weather=1,302937,1201614,e69dade5b79e");
    }
    if (exercise_vote && loop_index==73) {
        assert(test_weather.city.enabled);
        test_weather.data=(wx_sample){1797774300u,-12,73,1};
    }
    if (exercise_vote && (loop_index==75 || loop_index==79)) now+=30000000000ULL;
    if (exercise_vote && (loop_index==77 || loop_index==81)) {
        assert(latest.weather && boost && wire[matrix_index(PC_LAYOUT,31,7)]);
        if (loop_index==77) now+=5000000000ULL;
        else return pc_parse_command("mode=date");
    }
    if (exercise_vote && loop_index==79) assert(!latest.weather && !boost);
    if (exercise_vote && loop_index==82) {
        assert(latest.mode==PC_DATE && !latest.weather && !boost);
        return pc_parse_command("mode=clock");
    }
    if (exercise_vote && loop_index==84) {
        test_weather.city.enabled=0;
        return pc_parse_command("mode=weather");
    }
    if (exercise_vote && loop_index==85) {
        assert(pinned && latest.mode==PC_WEATHER_MODE && latest.weather && !boost);
        paused_frames=frames;
        now+=40000000000ULL;
    }
    if (exercise_vote && loop_index==90) {
        assert(latest.weather && frames==paused_frames && !boost);
        test_weather.data.degrees=24;
    }
    if (exercise_vote && loop_index==91) {
        assert(frames==paused_frames+1 && !boost);
        test_weather=(wx_state){0};
    }
    if (exercise_vote && loop_index==92) {
        assert(latest.weather && !boost && frames==paused_frames+2);
        assert(wire[matrix_index(PC_LAYOUT,12,3)]);
        return pc_parse_command("mode=clock");
    }
    if (exercise_vote && loop_index==93) assert(!pinned && !latest.weather && latest.mode==PC_CLOCK);
    if (exercise_vote && loop_index==49) sample=1+23*3600000u;
    if (exercise_vote && loop_index==50) return pc_parse_command("schedule=123000700");
    return (pc_command){0};
}
void pc_web_report(const pc_state *state,const uint32_t *frame,matrix_layout layout,const pc_art *pictures)
{
    assert(pictures==album);
    assert(!mask && layout==PC_LAYOUT);
    if (frame) {assert(frame==wire);reports++;}
    latest=*state;
}
static void test_art(void)
{
    pc_load_art();
    assert(boot_id==2 && !art_writes && sizeof(pc_art)==129);
    char body[7+MATRIX_COUNT+1]="store=1";
    char json[800];
    assert(pc_album_json(json,sizeof(json),album) && !strcmp(json,"[\"\",\"\",\"\"]"));
    const char *bad[]={"store=","store=0","store=4","store=1abc","erase=0",
                       "erase=4","erase=1x","boot=10","intro=-1","boot=x",
                       "boot=1&effect=","intro=2&effect=x","intro=3&effect=10",
                       "boot=7&effect=1&level=1","boot=&effect=2","boot=1&effect=-1"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!pc_parse_command(bad[i]).field);
    memset(body+7,'0',MATRIX_COUNT);
    assert(!pc_parse_command(body).field);
    body[262]='9';
    assert(!pc_parse_command(body).field);
    body[262]='8';
    assert(pc_parse_command(body).field==PC_STORE);
    body[6]='4';
    assert(!pc_parse_command(body).field);
    pc_apply_command(pc_parse_command("boot=7"),&view,0);
    assert(boot_id==2 && !art_writes);
    for (unsigned k=0;k<3;k++) {
        body[6]=(char)('1'+k);
        for (unsigned i=0;i<MATRIX_COUNT;i++) body[7+i]=(char)('0'+(i+k)%9);
        pc_command cmd=pc_parse_command(body);
        assert(cmd.field==PC_STORE && cmd.value==k);
        pc_apply_command(cmd,&view,0);
        pc_apply_command(cmd,&view,0);
        assert(art_writes==k+1);
    }
    memset(album,0,sizeof(album));
    pc_load_art();
    pc_report_ui(&view,0);
    assert(latest.filled==7 && latest.boot==2 && !latest.intro);
    assert(pc_album_json(json,sizeof(json),album) && strlen(json)==778);
    assert(!pc_album_json(json,778,album));
    for (unsigned k=0;k<3;k++)
        for (unsigned i=0;i<MATRIX_COUNT;i++) assert(json[2+259*k+i]=='0'+(int)((i+k)%9));
    /* V8.2 saved only the content ID. Preserve its appearance on upgrade. */
    boot_present=1;
    flash_boot=8;
    pc_load_art();
    assert(boot_id==8 && boot_effect==PC_CENTRE && art_writes==3);
    flash_boot=5;
    pc_load_art();
    assert(boot_id==5 && boot_effect==PC_DIRECT && art_writes==3);
    pc_apply_command(pc_parse_command("boot=9"),&view,0);
    pc_apply_command(pc_parse_command("erase=3"),&view,0);
    assert(boot_id==9 && art_writes==4 && pc_art_valid(album+2));
    boot_id=0;
    pc_load_art();
    assert(boot_id==9 && boot_effect==PC_CENTRE);
    pc_apply_command(pc_parse_command("boot=9&effect=4"),&view,0);
    pc_apply_command(pc_parse_command("boot=9&effect=4"),&view,0);
    boot_id=boot_effect=0;
    pc_load_art();
    pc_report_ui(&view,0);
    assert(art_writes==5 && latest.boot==9 && latest.effect==PC_FROM_RIGHT);
    pc_apply_command(pc_parse_command("intro=9&effect=3"),&view,0);
    assert(!player.frames[0].ink[31] && player.frames[0].ink[0]==2);
    assert(boot_effect==PC_FROM_RIGHT && art_writes==5);
    pc_cancel_intro();
    unsigned pending=boot_id;
    pc_view first={0};
    pc_step_intro(&pending,&first,PC_SYNCED,1,0);
    assert(player.frames[0].ink[31]==6 && !player.frames[0].ink[0]);
    pc_cancel_intro();
    pc_apply_command(pc_parse_command("intro=9"),&view,0);
    assert(pc_canvas_read(&view) && view.intro==9 && view.animated);
    pc_cancel_intro();
    pc_canvas_read(&view);
    assert(!view.ceiling && !view.intro);
    asleep=1;
    pc_show_intro(9,PC_CENTRE);
    assert(!player.intro);
    asleep=0;
    fail_write=1;
    pc_set_boot(0,PC_DIRECT);
    pc_save_art(0,NULL);
    assert(boot_id==9 && boot_effect==PC_FROM_RIGHT && pc_art_valid(album));
    fail_write=0;
    fail_read=1;
    pc_save_art(0,NULL);
    pc_set_boot(0,PC_DIRECT);
    assert(boot_id==9 && boot_effect==PC_FROM_RIGHT && pc_art_valid(album));
    fail_read=0;
    pc_set_boot(0,PC_DIRECT);
    pc_apply_command(pc_parse_command("erase=3"),&view,0);
    flash_slots[1].packed[12]=0xff;
    pc_load_art();
    assert(!boot_id && !album[0].version && !album[1].version && !album[2].version);
    flash_pair[1]=255;
    flash_boot=255;
    pc_load_art();
    assert(!boot_id);
    puts("PASS: three packed art slots, persistence, readback failure, boot selection and deletion guard");
}

static void test_intro_priority(void)
{
    pc_view first={0};
    unsigned pending=2;
    daily.enabled=1;
    pc_step_intro(&pending,&first,PC_WAIT_NTP,0,0);
    assert(pending==2 && !player.intro);
    pc_run_plan(23*3600,PC_SYNCED);
    pc_step_intro(&pending,&first,PC_SYNCED,1,0);
    assert(asleep && !pending && !player.intro);
    pc_run_plan(8*3600,PC_SYNCED);
    pc_step_intro(&pending,&first,PC_SYNCED,1,0);
    assert(!asleep && !pending && !player.intro);
    pending=2;
    pc_step_intro(&pending,&first,PC_SYNCED,1,0);
    assert(!pending && player.intro==2);
    pc_canvas_read(&first);
    pc_step_intro(&pending,&first,PC_SETUP,1,0);
    assert(!player.intro);
    first=(pc_view){0};
    daily.enabled=0;
    pending=2;
    pc_step_intro(&pending,&first,PC_JOINING,0,1);
    assert(!pending && !player.intro);
    pending=2;
    pc_step_intro(&pending,&first,PC_JOINING,0,0);
    assert(!pending && player.intro==2);
    pc_canvas_read(&first);
    asleep=1;
    pc_step_intro(&pending,&first,PC_JOINING,0,0);
    assert(!player.intro);
    asleep=0;
    pc_canvas_read(&view);
    puts("PASS: first sync, skipped night intro, AP priority, manual cancellation and immediate boot");
}

static void test_schedule(void)
{
    const char *bad[]={"schedule=","schedule=12300070","schedule=1230007000",
        "schedule=223000700","schedule=124000700","schedule=123600700",
        "schedule=123002400","schedule=123000760","schedule=107000700",
        "schedule=000000000","schedule=1230a0700","schedule=123000700&power=1"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!pc_parse_command(bad[i]).field);
    pc_load_plan();
    pc_report_ui(&view,0);
    assert(!latest.timer && latest.off==1380 && latest.wake==420 && !plan_writes);
    pc_command night=pc_parse_command("schedule=123000700");
    assert(night.field==PC_SCHEDULE);
    fail_write=1;
    pc_apply_command(night,&view,0);
    assert(!daily.enabled && !plan_writes);
    fail_write=0;
    fail_read=1;
    pc_apply_command(night,&view,0);
    assert(!daily.enabled && plan_writes==1);
    fail_read=0;
    pc_apply_command(night,&view,0);
    assert(daily.enabled && plan_writes==2);
    daily.enabled=0;
    pc_load_plan();
    assert(daily.enabled && pc_wake_minute(daily)==420);
    pc_run_plan(PC_UNSYNCED,PC_WAIT_NTP);
    assert(!asleep && plan_phase==PLAN_IDLE);
    pc_run_plan(23*3600,PC_SYNCED);
    assert(asleep);
    pc_run_plan(0,PC_OFFLINE);
    assert(asleep);
    pc_action(3,PC_KEY_HOLD,PC_OFFLINE,&view,1);
    pc_apply_command(night,&view,2);
    pc_run_plan(1,PC_OFFLINE);
    assert(!asleep && plan_writes==2);
    pc_run_plan(7*3600-1,PC_OFFLINE);
    assert(!asleep);
    pc_run_plan(7*3600,PC_OFFLINE);
    assert(!asleep && plan_phase==PLAN_AWAKE);
    pc_apply_command(pc_parse_command("power=0"),&view,3);
    pc_run_plan(12*3600,PC_SYNCED);
    assert(asleep);
    pc_run_plan(23*3600,PC_SYNCED);
    pc_run_plan(7*3600+1,PC_SYNCED);
    assert(!asleep);
    pc_run_plan(23*3600+1,PC_SETUP);
    assert(!asleep);
    pc_run_plan(23*3600+1,PC_SYNCED);
    assert(asleep);
    pc_apply_command(pc_parse_command("schedule=023000700"),&view,4);
    assert(!asleep && !daily.enabled);
    pc_run_plan(23*3600,PC_SYNCED);
    assert(!asleep);
    /* Check every minute against elapsed time since off, including a
     * one-minute interval ending at midnight and a same-day nap. */
    const char *plans[]={"schedule=123000700","schedule=112151330",
                         "schedule=123590000","schedule=100002359"};
    for (unsigned i=0;i<sizeof(plans)/sizeof(*plans);i++) {
        pc_apply_command(pc_parse_command(plans[i]),&view,5);
        pc_report_ui(&view,0);
        assert(latest.timer);
        unsigned span=(latest.wake+1440-latest.off)%1440;
        for (unsigned t=0;t<2880;t++) {
            pc_run_plan(pc_local_seconds(1,t*60000000ULL),PC_OFFLINE);
            assert(asleep==((t+1440-latest.off)%1440<span));
        }
    }
    plan_blob[2]=24;
    pc_load_plan();
    assert(!daily.enabled && pc_off_minute(daily)==1380 && !asleep);
    puts("PASS: daily schedule, 11520 offline minutes, manual override, storage and recovery");
}

static void test_web(void)
{
    memcpy(legacy,(unsigned char[]){1,1,6,2},4);
    pc_load_options();
    assert(options.font==1 && options.tint==6 && brightness==75 && options.blink && !options.h12);
    const char *bad[]={"","tint=7","level=4","blink=11","mode=Date","power=-1","pause=",
        "next=1","font=0&level=1","h12=1 ","tint=00","power="};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!pc_parse_command(bad[i]).field);
    pc_apply_command(pc_parse_command("font=0"),&view,1);
    pc_apply_command(pc_parse_command("tint=0"),&view,2);
    pc_apply_command(pc_parse_command("level=3"),&view,3);
    pc_apply_command(pc_parse_command("h12=1"),&view,4);
    pc_apply_command(pc_parse_command("blink=0"),&view,5);
    pc_report_ui(&view,0);
    assert(latest.save==1 && latest.h12 && !latest.blink && brightness==100);
    for (unsigned h=0;h<24;h++) {
        matrix_t expected={0};
        expected.layout=panel.layout;
        matrix_clock(&expected,((h+11)%12+1)*3600+300,FONT_CLASSIC);
        pc_render(h*3600+301,PC_SYNCED,0);
        assert(!panel.hide_colon && !memcmp(expected.pixels,panel.pixels,sizeof(panel.pixels)));
    }
    pc_save_options(2000004);
    assert(writes==1);
    fail_write=1;
    pc_save_options(2000005);
    pc_report_ui(&view,0);
    assert(latest.save==2);
    fail_write=0;
    pc_apply_command(pc_parse_command("blink=0"),&view,6);
    pc_save_options(2000006);
    pc_load_options();
    assert(writes==2 && options.h12 && !options.blink && !options.font && !options.tint);
    pc_apply_command(pc_parse_command("power=0"),&view,7);
    pc_report_ui(&view,0);
    assert(!latest.power && !latest.save);
    pc_apply_command(pc_parse_command("power=1"),&view,8);
    pc_apply_command(pc_parse_command("mode=motion"),&view,9);
    pc_canvas_read(&view);
    assert(view.animated && view.preset==1);
    pc_apply_command(pc_parse_command("pause=1"),&view,10);
    pc_canvas_read(&view);
    assert(view.paused);
    pc_apply_command(pc_parse_command("next=0"),&view,11);
    pc_canvas_read(&view);
    assert(view.preset==2 && !view.paused);
    pc_apply_command(pc_parse_command("mode=still"),&view,12);
    pc_canvas_read(&view);
    assert(!view.animated && view.preset==1);
    pc_apply_command(pc_parse_command("mode=clock"),&view,13);
    pc_canvas_read(&view);
    assert(!view.ceiling);
    uint32_t pixels[MATRIX_COUNT]={0};
    char rgb[3*MATRIX_COUNT+1];
    pixels[0]=0x03020500;
    pixels[255]=0x08000000;
    pixels[7]=0x00080000;
    pixels[248]=0x00000800;
    pc_preview(rgb,pixels,COLUMN_SNAKE);
    assert(strlen(rgb)==768 && !strncmp(rgb,"235",3) && !strncmp(rgb+31*3,"080",3));
    assert(!strncmp(rgb+224*3,"800",3) && !strcmp(rgb+255*3,"008"));
    options.blink=1;
    options.h12=0;
}
static void poll(enum pc_status status,unsigned count)
{
    while (count--) {
        us+=20000;
        pc_poll_keys(status,&view,us);
        unsigned rev=view.revision;
        pc_canvas_read(&view);
        if (rev!=view.revision) {page_mode=PC_CLOCK;rotation=0;}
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
    assert(page_mode==PC_DATE);
    pc_render(0,PC_SYNCED,1231);
    assert(panel.pixels[matrix_index(panel.layout,15,3)].r==4);
    click(&font_key_level);
    assert(options.font==FONT_WIDE);
    twice(&font_key_level);
    assert(options.tint==1 && options.font==FONT_WIDE);
    click(&key_level);
    assert(page_mode==PC_WEATHER_MODE && !view.ceiling);
    click(&font_key_level);
    assert(options.font==FONT_WIDE);
    click(&key_level);
    assert(page_mode==PC_CLOCK && view.ceiling && !view.animated && view.preset==1);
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
    assert(!view.ceiling && page_mode==PC_CLOCK && canvas_exits==1);
    click(&key_level);
    twice(&key_level);
    assert(page_mode==PC_CLOCK && !view.ceiling && canvas_exits==2);
    press(&key_level,180);
    assert(setup_calls==1 && page_mode==PC_CLOCK && canvas_exits==3);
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
    options=(pc_options){2,0,0,3,0,1};
    pc_load_options();
    assert(options.tint==1 && options.font==FONT_WIDE && options.level==0 && brightness==25);
    stored[2]=255;
    options=(pc_options){2,0,0,3,0,1};
    pc_load_options();
    assert(!options.tint && brightness==100);
}

/* Simulate a bus that is slow in two of three calibration windows. */
static unsigned probe_calls,slow_windows;
static uint32_t noisy(uint32_t word,uint32_t hi,uint32_t lo,unsigned spin)
{
    assert(!mask);
    unsigned window=probe_calls++/65;
    slow=(window<3 && ((1u<<window)&slow_windows));
    uint32_t cfg=pc_fast(word,hi,lo,spin);
    slow=0;
    return cfg;
}

static void check_timing(pc_timing *mode)
{
    unsigned good=0;
    slow_windows=6;
    assert(pc_measure((pc_timing){noisy,0},64,&good)>PC_MAX_NS && good==1);
    probe_calls=0;
    slow_windows=2;
    assert(pc_in_range(pc_measure((pc_timing){noisy,0},64,&good)) && good==2);
    unsigned sent=frames,replayed=led_stats.replayed,late=led_stats.outliers;
    stalls=1;
    assert(!pc_present(mode,NULL) && frames==sent+2 && !mask);
    assert(led_stats.replayed==replayed+1 && led_stats.outliers==late+1);
    stalls=2;
    assert(!pc_present(mode,NULL) && frames==sent+4 && !mask && !stalls);
    assert(led_stats.replayed==replayed+2 && led_stats.outliers==late+3);
    /* 800 ns can corrupt a single symbol without changing the whole
     * frame's elapsed time by even one coarse RTC tick. */
    tick_period=320000;
    extra_ns=800;
    stalls=1;
    unsigned probed=led_stats.probed,spikes=led_stats.spikes;
    led_stats.peak_ns=0;
    assert(!pc_present(mode,NULL) && frames==sent+6 && !stalls);
    assert(led_stats.probed==probed+2 && led_stats.spikes==spikes+1);
    assert(led_stats.peak_pixel==99 && led_stats.peak_ns>=790 && led_stats.peak_ns<=820);
    assert(led_stats.outliers==late+3 && led_stats.replayed==replayed+3);
    tick_period=32; /* 32 kHz SysTick, reduced DWT without a counter */
    test_ctrl=PC_NO_CYC;
    assert(!pc_present(mode,NULL) && frames==sent+7 && led_stats.probed==probed+2);
    assert(led_stats.unavailable==1 && !test_trace && test_ctrl==PC_NO_CYC);
    /* A 92 us stall evades the old broad frame limits, but the RTC can
     * detect a shift of three ticks even without a cycle counter. */
    unsigned drift=led_stats.drift;
    extra_ns=92000;
    stalls=1;
    assert(!pc_present(mode,NULL) && frames==sent+9 && !stalls);
    assert(led_stats.drift>drift && led_stats.outliers==late+3);
    assert(!pc_present(mode,NULL) && frames==sent+10);
    /* A cycle counter with a nonzero origin, including wrap in the first
     * pixel. Preserve unrelated trace bits and never reset the count. */
    test_ctrl=0x4000000;
    test_trace=0x10000;
    uint32_t original_trace=test_trace;
    unsigned cycles=led_stats.cycles;
    pc_window w;
    rtos_delay_milliseconds(2);
    cycle_offset=UINT32_MAX-5000-(uint32_t)(now*320/1000);
    assert(!pc_stream(*mode,&w) && w.cycles && edge_ticks[1]<edge_ticks[0]);
    ++led_stats.tx;
    assert(!pc_pixel_delay(&w,(unsigned)(w.end-w.begin)));
    assert(led_stats.cycles==cycles+1 && test_ctrl==0x4000000 && test_trace==original_trace);
    test_trace|=PC_TRACE_EN;
    test_ctrl|=PC_CYC_EN;
    extra_ns=310;
    stalls=1;
    assert(!pc_present(mode,NULL) && frames==sent+13 && !stalls);
    assert(led_stats.cycles==cycles+3 && led_stats.spikes==spikes+2);
    assert(test_trace==(original_trace|PC_TRACE_EN) && test_ctrl==0x4000001);
    stopped=1;
    unsigned invalid=led_stats.invalid;
    assert(!pc_present(mode,NULL) && frames==sent+14 && led_stats.invalid==invalid+1);
    stopped=0;
    assert(led_stats.tx==led_stats.probed+led_stats.unavailable+led_stats.invalid);
    test_trace=test_ctrl=0;
    tick_period=320000;
    memset(edge_ticks,0,sizeof(edge_ticks));
    w=(pc_window){.period=tick_period};
    assert(!pc_pixel_delay(&w,7656) && led_stats.invalid==invalid+2);
    assert(led_stats.probed==probed+5);
    assert(led_stats.tx==frames);

    /* Continuous small spikes must not double every update. A gross
     * timing violation is still retried during the holdoff. */
    unsigned before=frames;
    tick_period=32;
    extra_ns=310;
    stalls=2;
    assert(!pc_present(mode,NULL) && frames==before+2 && led_stats.holdoff==8);
    extra_ns=700000;
    stalls=1;
    assert(!pc_present(mode,NULL) && frames==before+4 && led_stats.holdoff==7);
    extra_ns=310;
    stalls=7;
    for (unsigned i=0;i<7;i++) assert(!pc_present(mode,NULL));
    assert(frames==before+11 && !led_stats.holdoff && led_stats.skipped==7);
    stalls=1;
    assert(!pc_present(mode,NULL) && frames==before+13);
    assert(!test_trace && !test_ctrl);
    assert(led_stats.tx==frames);
}

/* The board reported peaks around 17.9 us in the four-corner test.
 * Inject stalls on primary frames and on their corrections. */
static void check_long_stalls(pc_timing *mode)
{
    pc_drawing corners={0};
    corners.ink[0]=corners.ink[31]=corners.ink[224]=corners.ink[255]=4;
    unsigned start=frames,replayed=led_stats.replayed;
    unsigned skipped=led_stats.skipped;
    assert(!led_stats.long_frames && !led_stats.tail_long);
    extra_ns=17900;
    led_stats.holdoff=8;
    stalls=1;
    assert(!pc_present(mode,&corners) && frames==start+2 && !stalls);
    assert(led_stats.long_frames==1 && !led_stats.long_replays && !led_stats.tail_long);
    assert(led_stats.skipped==skipped && led_stats.holdoff==7);
    uint32_t expected[MATRIX_COUNT];
    memcpy(expected,wire,sizeof(wire));

    /* The first replay also stalls. One clean rescue is allowed. */
    stalls=2;
    assert(!pc_present(mode,&corners) && frames==start+5 && !stalls);
    assert(led_stats.long_frames==3 && led_stats.long_replays==1);
    assert(led_stats.second_replays==1 && !led_stats.tail_long && led_stats.second_wait==8);
    /* A burst cannot trigger three sends on every refresh. */
    for (unsigned i=0;i<7;i++) {
        stalls=2;
        assert(!pc_present(mode,&corners) && !stalls);
        assert(led_stats.tail_long==i+1 && led_stats.second_replays==1);
    }
    assert(frames==start+19 && led_stats.second_wait==1);
    stalls=3;
    assert(!pc_present(mode,&corners) && !stalls && frames==start+22);
    assert(led_stats.tail_long==8 && led_stats.second_replays==2);
    assert(led_stats.long_frames==20 && led_stats.long_replays==10);
    assert(led_stats.replayed==replayed+12 && led_stats.skipped==skipped);
    assert(!memcmp(expected,wire,sizeof(wire)) && !mask && !test_trace && !test_ctrl);
    assert(!pc_present(mode,&corners) && frames==start+23);
    assert(led_stats.tx==frames);
}

/* Same source ink must give identical RGB values on both the LED bus
 * and the web preview. Include the separator and the network marker in
 * the load, but do not compare them against the digits. */
static void check_colours(const uint32_t *encoded,unsigned tint)
{
    unsigned sum=0;
    uint32_t digit=0,separator=0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        pixel_rgb p=panel.pixels[i];
        uint32_t w=encoded[i];
        unsigned g=w>>24,r=(w>>16)&255u,b=(w>>8)&255u;
        sum+=r+g+b;
        assert(r<=MATRIX_MAX_LEVEL && g<=MATRIX_MAX_LEVEL && b<=MATRIX_MAX_LEVEL);
        assert(!!r==!!p.r && !!g==!!p.g && !!b==!!p.b);
        if (p.r==4 && p.g==1 && !p.b) {
            if (!separator) separator=w;
            assert(w==separator && r>g && g>0);
        }
        if (p.r==tints[tint].r && p.g==tints[tint].g && p.b==tints[tint].b) {
            if (!digit) digit=w;
            assert(w==digit);
            if (tint==6) assert(r==g && g==b && b>0);
        }
    }
    assert(digit && separator && sum<=MATRIX_BUDGET);
}

static void check_preview_1844(void)
{
    char rgb[MATRIX_COUNT*3+1];
    panel.brightness=100;
    options.font=FONT_CLASSIC;
    for (unsigned tint=5;tint<=6;tint++) {
        options.tint=tint;
        pc_render(18*3600+44*60+44,PC_SYNCED,0);
        matrix_encode(&panel,wire);
        pc_preview(rgb,wire,panel.layout);
        unsigned dots=0,lit=0;
        for (unsigned i=0;i<MATRIX_COUNT;i++) {
            unsigned x=i%32u,y=i/32u;
            const char *code=rgb+3*i;
            if ((x==15 || x==16) && (y==2 || y==4)) {
                assert(!memcmp(code,tint==5 ? "310" : "210",3));
                dots++;
            } else if (memcmp(code,"000",3)) {
                assert(!memcmp(code,tint==5 ? "203" : "222",3));
                lit++;
            }
        }
        assert(dots==4 && lit==55);
    }
}

static void check_blink(void)
{
    uint32_t even[MATRIX_COUNT],odd[MATRIX_COUNT];
    for (unsigned font=0;font<FONT_COUNT;font++) {
        options.font=font;
        for (unsigned tint=0;tint<TINT_COUNT;tint++) {
            options.tint=tint;
            for (unsigned level=25;level<=100;level+=25) {
                panel.brightness=level;
                page_mode=PC_DATE;
                pc_render(0,PC_JOINING,1231);
                matrix_encode(&panel,even);
                check_colours(even,tint);
                page_mode=PC_CLOCK;
                pc_render(18*3600+48*60,PC_WAIT_NTP,0);
                matrix_encode(&panel,even);
                check_colours(even,tint);
                for (unsigned minute=0;minute<1440;minute++) {
                    pc_render(minute*60,PC_SYNCED,0);
                    matrix_encode(&panel,even);
                    check_colours(even,tint);
                    pc_render(minute*60+1,PC_SYNCED,0);
                    matrix_encode(&panel,odd);
                    for (unsigned i=0;i<MATRIX_COUNT;i++) {
                        if (i==matrix_index(PC_LAYOUT,15,2) || i==matrix_index(PC_LAYOUT,15,4) ||
                            i==matrix_index(PC_LAYOUT,16,2) || i==matrix_index(PC_LAYOUT,16,4)) {
                            assert(even[i] && !odd[i]);
                        } else assert(even[i]==odd[i]);
                    }
                }
            }
        }
    }
    pc_render(PC_UNSYNCED,PC_OFFLINE,0);
    assert(!panel.hide_colon);
    options.font=FONT_CLASSIC;
    options.tint=0;
}

int main(void)
{
    assert(!pc_init());
    test_controls();
    test_web();
    test_schedule();
    test_art();
    test_intro_priority();
    check_preview_1844();
    check_blink();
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
    assert(led_stats.post==1 && !led_stats.outliers && !led_stats.replayed);
    assert(led_stats.probed==1 && !led_stats.spikes && led_stats.last_us<7800);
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
    check_timing(&mode);
    check_long_stalls(&mode);
    freeze=1;
    assert(pc_present(&mode,NULL)==-10 && !mask);
    freeze=0; slow=1;
    assert(pc_present(&mode,NULL)==-11);
    slow=0;
    assert(!pc_release(&voted));
    tick_period=32;
    exercise_vote=1;
    display_ticks=0;
    sample=1; /* already synchronised, now offline */
    unsigned before=frames;
    assert(pc_display(&mode,&voted)==-25 && !mask && pixels==4);
    assert(!test_ctrl && !test_trace);
    assert(reports>0);
    assert(panel.brightness==50 && frames>=before+3 && !strcmp(pc_bad_stage,"send"));
    assert(!pc_release(&voted)&&!boost&&requests==releases);
    puts("PASS: 18:44 web preview, 80640 colour and blink pairs, keys, settings, post-IRQ delay, SysTick, DWT wrap, 310 ns jitter, 17.9 us stalls, RTC fallback, bounded replay, animation sleep/wake, pinned weather, placeholder, cached weather, date override, boost and fault stop");
}
