/* Host-only GPIO/RTC model for test_transport.c. No board I/O.
 * Inject a slow slot, a pending interrupt and a pin reassignment.
 * Timing here is synthetic and cannot establish physical pulse widths. */
#include <assert.h>
#define BK_LOGW(tag,...) printf(__VA_ARGS__)
#define BK_LOGE(tag,...) printf(__VA_ARGS__)
#define BK_LOGI(tag,...) printf(__VA_ARGS__)
enum {BK_OK=0,GPIO_25=25,GPIO_OUTPUT_ENABLE,GPIO_PULL_DISABLE,GPIO_SECOND_FUNC_DISABLE,PM_DEV_ID_GPIO,PM_CPU_FRQ_320M,PM_CPU_FRQ_DEFAULT};
enum {GPIO_22=22,GPIO_23=23,GPIO_24=24,GPIO_INPUT_ENABLE=2,GPIO_PULL_UP_EN=2,BK_ERR_GPIOS_MAP_NONE=-99};
static int key_level=1, font_key_level=1, light_key_level=1, key_configs;
int bk_gpio_get_input(int pin){assert(pin==22 || pin==23 || pin==24);return pin==22 ? key_level : pin==23 ? font_key_level : light_key_level;}
typedef int bk_err_t;
typedef void *beken_thread_t;
typedef struct {int io_mode,pull_mode,func_mode;} gpio_config_t;
#include <stdio.h>
#include <string.h>
#undef PC_P25
static unsigned fake_reg=0x30101,mask,boost,freeze,frames,group,pixels,pending_irq,delivered_irq,fault,slow,requests,releases;
static uint64_t now,prev;
static unsigned display_ticks;
#define PC_P25 fake_reg
static uint32_t pc_mask(void){assert(!mask && !group);mask=1;return 0;}
static void pc_restore(uint32_t saved){
    assert(mask && !saved);mask=0;
    if(!fault)assert(group==MATRIX_COUNT);
    group=0;
    if(pending_irq){
        assert(pixels==MATRIX_COUNT);
        pending_irq=0; delivered_irq++; now+=1200000;
    }
}
static void pc_write(uint32_t w){fake_reg=w;}
int bk_gpio_driver_init(void){return 0;}
void bk_init(void){}
int gpio_dev_unmap(int pin){assert(pin==25 || pin==22 || pin==23 || pin==24);return 0;}
int bk_gpio_set_config(int pin,gpio_config_t *cfg){
    if(pin==22 || pin==23 || pin==24){
        assert(cfg->io_mode==GPIO_INPUT_ENABLE&&cfg->pull_mode==GPIO_PULL_UP_EN);
        assert(cfg->func_mode==GPIO_SECOND_FUNC_DISABLE);
        key_configs++;
    }else assert(pin==25&&cfg->io_mode==GPIO_OUTPUT_ENABLE);
    return 0;
}
int bk_gpio_set_output_low(int pin){assert(pin==25);fake_reg=0x30101;return 0;}
void rtos_delay_milliseconds(unsigned t){
    assert(!mask);now+=t*1000000u;
    if(t==2)pixels=0;
    if(t==20 && ++display_ticks==150)fault=1;
}
int rtos_core0_create_thread(beken_thread_t *t,unsigned p,const char *s,void (*f)(void *),unsigned n,void *v){assert(t && p==7 && s && n==4096);f(v);return 0;}
void rtos_delete_thread(void *t){assert(!t);}
int bk_pm_module_vote_cpu_freq(int d,int f){
    assert(!mask&&d==PM_DEV_ID_GPIO);
    if(f==PM_CPU_FRQ_320M){requests++;boost=1;}else{releases++;boost=0;}
    return 0;
}
static unsigned tick_period=320000, extra_ns=700000;
#define PC_TICK_LOAD (tick_period-1u)
static uint32_t test_trace,test_ctrl,cycle_offset,cycle_reg,tick_reg;
static unsigned stopped;
#define PC_TICK_PTR (&tick_reg)
#define PC_CYCLE_PTR (&cycle_reg)
#define PC_DEMCR test_trace
#define PC_DWT_CTRL test_ctrl
#define PC_SYNC() ((void)0)
static uint32_t pc_mock_sample(volatile const uint32_t *ptr)
{
    assert(mask);
    if (ptr==PC_CYCLE_PTR) {
        assert((test_trace & (1u<<24)) && (test_ctrl & 1u));
        return stopped ? 0 : cycle_offset+(uint32_t)(now*320/1000);
    }
    assert(ptr==PC_TICK_PTR);
    return (uint32_t)(tick_period-1u-(now*320/1000)%tick_period);
}
#define PC_SAMPLE(ptr) pc_mock_sample(ptr)
uint64_t bk_aon_rtc_get_us(void){assert(!mask || !group || group==MATRIX_COUNT);now+=530;return freeze?0:now/30518*30518/1000;}
static unsigned stalls;
static uint32_t pc_fast(uint32_t word,uint32_t hi,uint32_t lo,unsigned spin){
    assert(!spin && lo==0x30100);
    now+=96*(boost&&!slow?312:407);
    if(!mask){assert(hi==lo&&!word);return fake_reg;}
    assert(hi==0x30102 && boost);
    if(!pixels)assert(now-prev>300000);
    prev=now;
    assert(pixels<256 && word==wire[pixels]);
    pixels++;group++;
    if(fault && pixels==4)fake_reg|=64;
    if (pixels==100 && stalls) { now+=extra_ns; stalls--; }
    if(pixels==256)frames++;
    return fake_reg;
}
#define pc_pad4 pc_fast
#define pc_pad8 pc_fast
#define pc_spin pc_fast

#define EF_NO_ERR 0
static unsigned char stored[6],legacy[4];
static unsigned char plan_blob[6];
static unsigned plan_writes,fail_read;
static unsigned art_writes;
static pc_art flash_slots[PC_ART_SLOTS];
static uint8_t flash_boot;
static int boot_present,effect_present;
static uint8_t flash_pair[2];
static void *art_record(const char *name,size_t n)
{
    if (!strcmp(name,"pc_boot_v2")) { assert(n==2); return flash_pair; }
    if (!strcmp(name,"pc_boot_v1")) { assert(n==1); return &flash_boot; }
    const char *keys[]={"pc_art1_v1","pc_art2_v1","pc_art3_v1"};
    for (unsigned i=0;i<PC_ART_SLOTS;i++) {
        if (!strcmp(name,keys[i])) {
            assert(n==sizeof(pc_art));
            return flash_slots+i;
        }
    }
    return NULL;
}
static unsigned fail_write;
static unsigned writes;
static size_t ef_get_env_blob(const char *name,void *buf,size_t n,size_t *size)
{
    void *rec=art_record(name,n);
    if (rec) {
        assert(!mask);
        if (rec==flash_pair && !effect_present) return *size=0;
        if (rec==&flash_boot && !boot_present) return *size=0;
        memcpy(buf,rec,n);
        return *size=fail_read ? n-1 : n;
    }
    if (!strcmp(name,"pc_sleep_v1")) {
        assert(!mask && n==sizeof(plan_blob));
        memcpy(buf,plan_blob,n);
        return *size=fail_read ? n-1 : n;
    }
    if (!strcmp(name,"pc_ui_v1")) {
        assert(n==sizeof(legacy));
        memcpy(buf,legacy,n);
        return *size=n;
    }
    assert(!strcmp(name,"pc_ui_v2") && n==sizeof(stored));
    memcpy(buf,stored,n);
    return *size=n;
}
static int ef_set_env_blob(const char *name,const void *buf,size_t n)
{
    void *rec=art_record(name,n);
    if (rec) {
        assert(!mask);
        if (fail_write) return -1;
        if (rec==flash_pair) effect_present=1;
        assert(rec!=&flash_boot);
        memcpy(rec,buf,n);
        art_writes++;
        return EF_NO_ERR;
    }
    if (!strcmp(name,"pc_sleep_v1")) {
        assert(!mask && n==sizeof(plan_blob));
        if (fail_write) return -1;
        memcpy(plan_blob,buf,n);
        plan_writes++;
        return EF_NO_ERR;
    }
    assert(!mask && !strcmp(name,"pc_ui_v2") && n==sizeof(stored));
    if (fail_write) return -1;
    memcpy(stored,buf,n);
    writes++;
    return EF_NO_ERR;
}
