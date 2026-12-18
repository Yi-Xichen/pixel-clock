/* Host-only GPIO/RTC model for test_transport.c. No board I/O.
 * Inject a slow slot, an interrupted frame and a pin reassignment.
 * Timing here is synthetic and cannot establish physical pulse widths. */
#define BK_LOGE(tag,...) printf(__VA_ARGS__)
#define BK_LOGI(tag,...) printf(__VA_ARGS__)
enum {BK_OK=0,GPIO_25=25,GPIO_OUTPUT_ENABLE,GPIO_PULL_DISABLE,GPIO_SECOND_FUNC_DISABLE,PM_DEV_ID_GPIO,PM_CPU_FRQ_320M,PM_CPU_FRQ_DEFAULT};
typedef int bk_err_t;
typedef void *beken_thread_t;
typedef struct {int io_mode,pull_mode,func_mode;} gpio_config_t;
#include <assert.h>
#include <stdio.h>
#include <string.h>
#undef PC_P25
static unsigned fake_reg=0x30101,mask,boost,freeze,frames,group,pixels,overruns,fault,slow,requests,releases;
static uint64_t now,prev;
static unsigned demo_ticks;
#define PC_P25 fake_reg
static uint32_t pc_mask(void){assert(!mask && !group);mask=1;return 0;}
static void pc_restore(uint32_t saved){
    assert(mask && !saved);mask=0;
    if(group)assert(group==4);
    group=0;
    if(overruns && pixels==12){now+=370000;overruns--;}
    if(fault)fake_reg|=64;
}
static void pc_write(uint32_t w){fake_reg=w;}
int bk_gpio_driver_init(void){return 0;}
void bk_init(void){}
int gpio_dev_unmap(int pin){assert(pin==25);return 0;}
int bk_gpio_set_config(int pin,gpio_config_t *cfg){assert(pin==25&&cfg->io_mode==GPIO_OUTPUT_ENABLE);return 0;}
int bk_gpio_set_output_low(int pin){assert(pin==25);fake_reg=0x30101;return 0;}
void rtos_delay_milliseconds(unsigned t){
    assert(!mask);now+=t*1000000u;
    if(t==2)pixels=0;
    if(t==50 && ++demo_ticks==50)fault=1;
}
int rtos_core0_create_thread(beken_thread_t *t,unsigned p,const char *s,void (*f)(void *),unsigned n,void *v){assert(t && p==7 && s && n==4096);f(v);return 0;}
void rtos_delete_thread(void *t){assert(!t);}
int bk_pm_module_vote_cpu_freq(int d,int f){
    assert(!mask&&d==PM_DEV_ID_GPIO);
    if(f==PM_CPU_FRQ_320M){requests++;boost=1;}else{releases++;boost=0;}
    return 0;
}
uint64_t bk_aon_rtc_get_us(void){assert(!mask);now+=530;return freeze?0:now/30518*30518/1000;}
static void pc_fast(uint32_t word,uint32_t hi,uint32_t lo,unsigned spin){
    assert(!spin && lo==0x30100);
    now+=96*(boost&&!slow?312:407);
    if(!mask){assert(hi==lo&&!word);return;}
    assert(hi==0x30102 && boost);
    if(!pixels)assert(now-prev>300000);
    prev=now;
    assert(pixels<256 && word==wire[pixels]);
    if(frames==0 || frames==4 || frames==261)assert(!word);
    else if(frames<=3) {
        const unsigned expected[]={0,0x80000,0x8000000,0x800};
        assert(word==(pixels?0:expected[frames]));
    }else if(frames<=260)assert((word!=0)==(pixels==frames-5));
    pixels++;group++;
    if(pixels==256)frames++;
}
#define pc_pad4 pc_fast
#define pc_pad8 pc_fast
#define pc_spin pc_fast
