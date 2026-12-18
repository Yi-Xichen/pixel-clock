/* WS25 v2. BK7258 AP c3b560f, GPIO25, U22, one GRB pixel.
 * The 48-edge serializer is calibrated while the output stays LOW.
 * Do not extend this IRQ-masked diagnostic to an entire panel.
 */
#include <stdint.h>
#include <os/os.h>
#include <components/system.h>
#include "bk_private/bk_init.h"
#include <driver/gpio.h>
#include <gpio_driver.h>
#include <driver/aon_rtc.h>
#include <soc/soc.h>

#define PC_TAG "ws25v2"
#define PC_PIN GPIO_25
#define PC_P25 (*(volatile uint32_t *)(uintptr_t)(SOC_AON_GPIO_REG_BASE + 25u*4u))
#define PC_OUT (1u << 1)
#define PC_UNSAFE ((1u<<6)|(1u<<3)|(1u<<12))
#define PC_EDGES 48u
#define PC_LIMIT 8u
#define PC_MAX_COUNT 512u
typedef struct { uint32_t level, count; } pc_edge;
typedef struct { uint32_t h0, l0, h1, l1; } pc_widths;
static pc_edge edges[PC_EDGES];
static beken_thread_t pc_task;
static uint32_t pc_low;

#ifndef PC_TEST
static inline uint32_t pc_mask(void)
{
    uint32_t old;
    __asm volatile("mrs %0, primask\n\tcpsid i" : "=r"(old) :: "memory");
    return old;
}
static inline void pc_restore(uint32_t old)
{
    __asm volatile("dsb\n\tmsr primask, %0" :: "r"(old) : "memory");
}
static inline void pc_write(uint32_t v) { PC_P25=v; }

/* Same loop for both edges and for the LOW-only timing measurements.
 * All counts are in [1,512]. No IRQ, peripheral poll or function call
 * inside the shift loop. One load pair and one store per edge. */
#ifdef __IRAM_SEC
__IRAM_SEC
#endif
__attribute__((noinline)) static void pc_shift(void)
{
    const pc_edge *p=edges;
    uint32_t cnt=PC_EDGES, level, delay;
    volatile uint32_t *reg=&PC_P25;
    __asm volatile(
        ".balign 4\n\t"
        "2: ldr.w %[v], [%[p]], #4\n\t"
        "ldr.w %[d], [%[p]], #4\n\t"
        "str.w %[v], [%[r]]\n\t"
        "1: subs.w %[d], %[d], #1\n\t"
        "bne.n 1b\n\t"
        "subs.w %[n], %[n], #1\n\t"
        "bne.n 2b\n\t"
        : [p] "+&r"(p), [n] "+&r"(cnt), [v] "=&r"(level), [d] "=&r"(delay)
        : [r] "r"(reg)
        : "cc", "memory");
}
#else
#include "pc_mock.h"
#endif

static int pc_init(void)
{
    bk_err_t rc=bk_gpio_driver_init();
    if (rc!=BK_OK) return (int)rc;
    int unmap=(int)gpio_dev_unmap(PC_PIN);
    gpio_config_t cfg={.io_mode=GPIO_OUTPUT_ENABLE,.pull_mode=GPIO_PULL_DISABLE,
                       .func_mode=GPIO_SECOND_FUNC_DISABLE};
    rc=bk_gpio_set_config(PC_PIN,&cfg);
    if (rc!=BK_OK) return (int)rc;
    rc=bk_gpio_set_output_low(PC_PIN);
    if (rc!=BK_OK) return (int)rc;
    uint32_t reg=PC_P25;
    BK_LOGI(PC_TAG,"WS25V2 GPIO unmap=%d cfg=0x%x\r\n",unmap,(unsigned)reg);
    if (reg & (PC_UNSAFE|PC_OUT)) return -25;
    /* Ignore input status, never acknowledge a GPIO interrupt by writing 1. */
    pc_low=reg & ~(1u|(1u<<13));
    return 0;
}
static int pc_gpio_ready(void)
{
    return (PC_P25 & ~(1u|(1u<<13)))==pc_low;
}
static void pc_flat(unsigned count)
{
    for (unsigned i=0;i<PC_EDGES;i++) {
        edges[i].level=pc_low;
        edges[i].count=count;
    }
}
/* RTC resolution is too coarse for one edge. Measure thousands of LOW
 * stores with IRQs enabled. Take the shorter samples to reject preemption. */
static unsigned pc_measure(unsigned repeats)
{
    unsigned best=0;
    for (unsigned k=0;k<3;k++) {
        if (!pc_gpio_ready()) return 0;
        pc_shift();
        uint64_t t=bk_aon_rtc_get_us();
        for (unsigned n=0;n<repeats;n++) pc_shift();
        uint64_t us=bk_aon_rtc_get_us()-t;
        if (us<50u || us>100000u) continue;
        unsigned ns=((unsigned)us*1000u+repeats*24u)/(repeats*PC_EDGES);
        if (!best || ns<best) best=ns;
    }
    return best;
}
static unsigned pc_fit(unsigned target,unsigned a,unsigned b)
{
    if (b<=a || target<=a) return 0;
    unsigned n=2u+((target-a)*30u+(b-a)/2u)/(b-a);
    return n<=PC_MAX_COUNT ? n : 0;
}
static int pc_tune(pc_widths *w)
{
    unsigned ns[4], steps[4];
    static const unsigned target[4]={320,935,685,615};
    static const unsigned lower[4]={260,860,610,580};
    static const unsigned upper[4]={365,985,780,700};
    pc_flat(2); unsigned a=pc_measure(144);
    pc_flat(32); unsigned b=pc_measure(144);
    BK_LOGI(PC_TAG,"WS25V2 RTC core=%d edge2=%u edge32=%u ns\r\n",
            rtos_get_core_id(),a,b);
    if (!a || !b) return -10;
    if (b<=a+25u || a>=target[0]) return -11;
    for (unsigned j=0;j<4;j++) {
        steps[j]=pc_fit(target[j],a,b);
        if (!steps[j]) return -12;
        pc_flat(steps[j]);
        ns[j]=pc_measure(144);
    }
    BK_LOGI(PC_TAG,"WS25V2 EST ns 0=%u/%u 1=%u/%u\r\n",ns[0],ns[1],ns[2],ns[3]);
    for (unsigned j=0;j<4;j++)
        if (ns[j]<lower[j] || ns[j]>upper[j]) return -13;
    w->h0=steps[0]; w->l0=steps[1]; w->h1=steps[2]; w->l1=steps[3];
    return 0;
}
static uint32_t pc_grb(unsigned r,unsigned g,unsigned b)
{
    if (r>PC_LIMIT) r=PC_LIMIT;
    if (g>PC_LIMIT) g=PC_LIMIT;
    if (b>PC_LIMIT) b=PC_LIMIT;
    return (g<<16)|(r<<8)|b;
}
static void pc_prepare(const pc_widths *w,uint32_t grb)
{
    for (unsigned i=0;i<24;i++) {
        unsigned bit=grb & (0x800000u>>i);
        edges[2*i]=(pc_edge){pc_low,bit?w->h1:w->h0};
        edges[2*i+1]=(pc_edge){pc_low,bit?w->l1:w->l0};
    }
}
static int pc_send(const pc_widths *w,uint32_t grb)
{
    pc_prepare(w,grb);
    unsigned ns=pc_measure(96);
    if (ns<580 || ns>685) {
        BK_LOGE(PC_TAG,"WS25V2 DRIFT avg=%u ns\r\n",ns);
        return -14;
    }
    for (unsigned i=0;i<PC_EDGES;i+=2) edges[i].level=pc_low|PC_OUT;
    uint32_t old=pc_mask();
    if (!pc_gpio_ready()) { pc_restore(old);return -25; }
    pc_shift();
    pc_write(pc_low);
    pc_restore(old);
    return 0;
}
static int pc_run(void)
{
    int rc=pc_init();
    if (rc) { BK_LOGE(PC_TAG,"WS25V2 GPIO failed %d\r\n",rc);return rc; }
    rtos_delay_milliseconds(500);
    pc_widths w={0};
    static const struct { const char *name; unsigned r,g,b; } tests[]={
        {"RED",8,0,0},{"GREEN",0,8,0},{"BLUE",0,0,8},{"OFF",0,0,0}
    };
    for (unsigned round=1;round<=3;round++) {
        for (unsigned i=0;i<4;i++) {
            uint32_t word=pc_grb(tests[i].r,tests[i].g,tests[i].b);
            for (unsigned tries=0;tries<3;tries++) {
                if (!i || tries) {
                    rc=pc_tune(&w);
                    if (rc) continue;
                }
                rc=pc_send(&w,word);
                if (!rc || rc==-25) break;
            }
            if (rc) return rc;
            BK_LOGI(PC_TAG,"WS25V2 %u/3 %s\r\n",round,tests[i].name);
            rtos_delay_milliseconds(1500);
        }
    }
    return 0;
}
static void pc_worker(void *arg)
{
    (void)arg;
    BK_LOGI(PC_TAG,"WS25V2 START core=%d P25 RTC GRB\r\n",rtos_get_core_id());
    int rc=pc_run();
    if (rc) { BK_LOGE(PC_TAG,"WS25V2 STOP code=%d\r\n",rc); }
    else { BK_LOGI(PC_TAG,"WS25V2 DONE\r\n"); }
    rtos_delete_thread(NULL);
}
int main(void)
{
    bk_init();
    int rc=rtos_core0_create_thread(&pc_task,7,
                                   "ws25v2",pc_worker,4096,0);
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"WS25V2 thread failed %d\r\n",rc);return 1; }
    return 0;
}
