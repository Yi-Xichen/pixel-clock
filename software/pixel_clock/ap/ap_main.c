/* WS25 v2.2. BK7258 AP c3b560f, GPIO25, U22, one GRB pixel.
 * The four-slot serializer is calibrated while the output stays LOW.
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
#include <modules/pm.h>

#define PC_TAG "ws25v2"
#define PC_PIN GPIO_25
#define PC_P25 (*(volatile uint32_t *)(uintptr_t)(SOC_AON_GPIO_REG_BASE + 25u*4u))
#define PC_OUT (1u << 1)
#define PC_UNSAFE ((1u<<6)|(1u<<3)|(1u<<12))
#define PC_SLOTS (24u * 4u)
#define PC_MIN_NS 302u
#define PC_MAX_NS 328u
#define PC_MAX_SPIN 64u

/* One selectable bit per byte, so a channel can only be 0 or 8. */
typedef struct { uint32_t high, low, green, red, blue; } pc_levels;
typedef void (*pc_shift_fn)(const pc_levels *, unsigned);
typedef struct { pc_shift_fn shift; unsigned spin; } pc_timing;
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

/* Each bit is HLLL (0) or HHLL (1). All values stay in registers for
 * the entire frame. Only bit 3 in each MSB-first byte can be set.
 * The assembler expands .rept at build time. No table reads, decisions
 * or branches between bits. The optional delay loop is identical in
 * every slot, and its counter always starts at one or more. */
#define PC_SLOT(value, pad) "str.w %[" #value "], [%[port]]\n\t" pad
#define PC_BIT(value, pad) \
    PC_SLOT(hi, pad) PC_SLOT(value, pad) PC_SLOT(lo, pad) PC_SLOT(lo, pad)
#define PC_BYTE(channel, pad) \
    ".rept 4\n\t" PC_BIT(lo, pad) ".endr\n\t" \
    PC_BIT(channel, pad) \
    ".rept 3\n\t" PC_BIT(lo, pad) ".endr\n\t"
#define PC_DELAY "mov.w %[d], %[spin]\n\t" \
                 "1: subs.n %[d], %[d], #1\n\t" "bne.n 1b\n\t"

#ifndef __IRAM_SEC
#define __IRAM_SEC
#endif
#define PC_WRITER(name, pad) \
    __IRAM_SEC __attribute__((noinline)) \
    static void name(const pc_levels *p, unsigned count) \
    { \
        unsigned delay; \
        __asm volatile( \
            ".balign 4\n\t" \
            PC_BYTE(green, pad) PC_BYTE(red, pad) PC_BYTE(blue, pad) \
            : [d] "=&l"(delay) \
            : [port] "r"(&PC_P25), [hi] "r"(p->high), [lo] "r"(p->low), \
              [green] "r"(p->green), [red] "r"(p->red), [blue] "r"(p->blue), \
              [spin] "r"(count) \
            : "cc", "memory"); \
    }
PC_WRITER(pc_fast, "")
PC_WRITER(pc_pad4, ".rept 4\n\tnop\n\t.endr\n\t")
PC_WRITER(pc_pad8, ".rept 8\n\tnop\n\t.endr\n\t")
PC_WRITER(pc_spin, PC_DELAY)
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
    BK_LOGI(PC_TAG,"WS25V2.2 GPIO unmap=%d cfg=0x%x\r\n",unmap,(unsigned)reg);
    if (reg & (PC_UNSAFE|PC_OUT)) return -25;
    /* Ignore input status, never acknowledge a GPIO interrupt by writing 1. */
    pc_low=reg & ~(1u|(1u<<13));
    return 0;
}
static int pc_gpio_ready(void)
{
    return (PC_P25 & ~(1u|(1u<<13)))==pc_low;
}

/* The input bit is not meaningful in output-only mode. Enable the input
 * buffer briefly without disabling the LOW driver. Never drive a test HIGH. */
static int pc_idle_check(void)
{
    if (!pc_gpio_ready() || (pc_low & (1u<<2))) return -25;
    int rc=bk_gpio_enable_input(PC_PIN);
    if (rc!=BK_OK) return rc;
    unsigned highs=0;
    for (unsigned i=0;i<8;i++) {
        rtos_delay_milliseconds(2);
        uint32_t reg=PC_P25;
        if ((reg & ~(1u|(1u<<13)))!=(pc_low|(1u<<2))) {
            rc=-25;
            break;
        }
        highs+=reg & 1u;
    }
    int restore=bk_gpio_disable_input(PC_PIN);
    if (rc || restore!=BK_OK || !pc_gpio_ready()) return -25;
    BK_LOGI(PC_TAG,"WS25V2.2 IDLE out=0 in_high=%u/8\r\n",highs);
    if (highs) {
        /* Avoid driving against another source if the pad reads HIGH. */
        int off=bk_gpio_disable_output(PC_PIN);
        BK_LOGE(PC_TAG,"WS25V2.2 idle mismatch, disable output rc=%d\r\n",off);
        return -26;
    }
    return 0;
}

/* Time many complete frames with interrupts enabled and P25 held LOW.
 * This includes call overhead and is only an estimate of the slot width. */
static unsigned pc_measure(pc_timing mode, unsigned repeats)
{
    const pc_levels flat={pc_low,pc_low,pc_low,pc_low,pc_low};
    unsigned best=0;
    for (unsigned k=0;k<3;k++) {
        if (!pc_gpio_ready()) return 0;
        mode.shift(&flat,mode.spin);
        uint64_t start=bk_aon_rtc_get_us();
        for (unsigned n=0;n<repeats;n++) mode.shift(&flat,mode.spin);
        uint64_t us=bk_aon_rtc_get_us()-start;
        if (us<50u || us>100000u) continue;
        unsigned slots=repeats*PC_SLOTS;
        unsigned ns=((unsigned)us*1000u+slots/2u)/slots;
        if (!best || ns<best) best=ns;
    }
    return best;
}

static int pc_in_range(unsigned ns)
{
    return ns>=PC_MIN_NS && ns<=PC_MAX_NS;
}

static int pc_tune(pc_timing *mode)
{
    static const pc_shift_fn fixed[]={pc_fast,pc_pad4,pc_pad8};
    unsigned ns=0;
    for (unsigned i=0;i<sizeof(fixed)/sizeof(fixed[0]);i++) {
        *mode=(pc_timing){fixed[i],0};
        ns=pc_measure(*mode,96);
        if (!i) { BK_LOGI(PC_TAG,"WS25V2.2 FAST slot=%u ns\r\n",ns); }
        if (!ns) return -10;
        if (!i && ns>PC_MAX_NS) return -11;
        if (pc_in_range(ns)) {
            BK_LOGI(PC_TAG,"WS25V2.2 PAD n=%u slot=%u ns\r\n",4*i,ns);
            return 0;
        }
        if (ns>PC_MAX_NS) break;
    }
    /* The loop can be faster than a fixed pad on a different bus clock.
     * Measure the actual writer for each candidate, without extrapolating. */
    unsigned left=1, right=PC_MAX_SPIN;
    while (left<=right) {
        unsigned mid=(left+right)/2;
        *mode=(pc_timing){pc_spin,mid};
        ns=pc_measure(*mode,64);
        if (!ns) return -10;
        if (pc_in_range(ns)) break;
        if (ns<PC_MIN_NS) left=mid+1;
        else right=mid-1;
    }
    BK_LOGI(PC_TAG,"WS25V2.2 SPIN n=%u slot=%u ns\r\n",mode->spin,ns);
    return pc_in_range(ns)?0:-13;
}

static int pc_send(pc_timing mode, unsigned r, unsigned g, unsigned b, int log_estimate)
{
    uint32_t high=pc_low|PC_OUT;
    const pc_levels frame={high,pc_low,g?high:pc_low,r?high:pc_low,b?high:pc_low};
    unsigned ns=pc_measure(mode,144);
    if (!pc_in_range(ns)) {
        BK_LOGE(PC_TAG,"WS25V2.2 DRIFT slot=%u ns\r\n",ns);
        return -14;
    }
    uint32_t old=pc_mask();
    if (!pc_gpio_ready()) { pc_restore(old);return -25; }
    mode.shift(&frame,mode.spin);
    pc_write(pc_low);
    pc_restore(old);
    if (log_estimate) {
        BK_LOGI(PC_TAG,"WS25V2.2 EST ns 0=%u/%u 1=%u/%u\r\n",ns,3*ns,2*ns,2*ns);
    }
    return 0;
}

typedef struct { const char *name; unsigned r,g,b; } pc_color;

/* Repeat only the first pixel. Each frame has its own LOW-only preflight
 * and latch gap. No extra GPIO transitions or long IRQ-masked bursts. */
static int pc_show(pc_timing *mode, int *voted, unsigned round, const pc_color *color)
{
    uint64_t start=0;
    unsigned frames=0;
    do {
        int rc=0;
        for (unsigned tries=0;tries<3;tries++) {
            if (!mode->shift || tries) rc=pc_tune(mode);
            if (!rc) rc=pc_send(*mode,color->r,color->g,color->b,!frames);
            if (!rc || rc==-25) break;
            if (!pc_gpio_ready()) return -25;
            if (!*voted && tries<2 && rc!=-10) {
                int vote=bk_pm_module_vote_cpu_freq(PM_DEV_ID_GPIO,PM_CPU_FRQ_320M);
                *voted=(vote==BK_OK);
                BK_LOGI(PC_TAG,"WS25V2.2 request 320M rc=%d\r\n",vote);
                rtos_delay_milliseconds(20);
            }
        }
        if (rc) return rc;
        if (!frames) {
            start=bk_aon_rtc_get_us();
            BK_LOGI(PC_TAG,"WS25V2.2 %u/3 %s\r\n",round,color->name);
        }
        ++frames;
        rtos_delay_milliseconds(10);
    } while (frames<160 && bk_aon_rtc_get_us()-start<1500000u);
    BK_LOGI(PC_TAG,"WS25V2.2 %s frames=%u\r\n",color->name,frames);
    return 0;
}

static int pc_run(int *voted)
{
    int rc=pc_init();
    if (rc) { BK_LOGE(PC_TAG,"WS25V2.2 GPIO failed %d\r\n",rc);return rc; }
    pc_timing mode={0};
    static const pc_color tests[]={
        {"RED",8,0,0},{"GREEN",0,8,0},{"BLUE",0,0,8},{"OFF",0,0,0}
    };
    for (unsigned round=1;round<=3;round++) {
        rc=pc_idle_check();
        if (rc) return rc;
        if (round==1) rtos_delay_milliseconds(500);
        for (unsigned i=0;i<4;i++) {
            rc=pc_show(&mode,voted,round,&tests[i]);
            if (rc) return rc;
        }
    }
    return 0;
}
static void pc_worker(void *arg)
{
    (void)arg;
    BK_LOGI(PC_TAG,"WS25V2.2 START core=%d P25 RTC GRB\r\n",rtos_get_core_id());
    int voted=0;
    int rc=pc_run(&voted);
    if (voted) {
        int release=bk_pm_module_vote_cpu_freq(PM_DEV_ID_GPIO,PM_CPU_FRQ_DEFAULT);
        if (release!=BK_OK) { BK_LOGE(PC_TAG,"WS25V2.2 release rc=%d\r\n",release); }
    }
    if (rc) { BK_LOGE(PC_TAG,"WS25V2.2 STOP code=%d\r\n",rc); }
    else { BK_LOGI(PC_TAG,"WS25V2.2 DONE\r\n"); }
    rtos_delete_thread(NULL);
}
int main(void)
{
    bk_init();
    int rc=rtos_core0_create_thread(&pc_task,7,
                                   "ws25v2",pc_worker,4096,0);
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"WS25V2.2 thread failed %d\r\n",rc);return 1; }
    return 0;
}
