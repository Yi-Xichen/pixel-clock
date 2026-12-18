/* BK7258 AP, P25 through U22 to the WS2812B DIN. The 24-bit writer
 * is calibrated at LOW. Interrupts resume between groups of four LEDs. */
#include <stdint.h>
#ifndef PC_TEST
#include <os/os.h>
#include <components/system.h>
#include "bk_private/bk_init.h"
#include <driver/gpio.h>
#include <gpio_driver.h>
#include <driver/aon_rtc.h>
#include <soc/soc.h>
#include <modules/pm.h>
#endif

#include "matrix.h"

#define PC_TAG "matrix"
#define PC_LAYOUT COLUMN_SNAKE
#define PC_BRIGHTNESS 100u
#define PC_GROUP 4u
#define PC_GROUP_LIMIT_US 200u
#if MATRIX_COUNT % PC_GROUP
#error "Incomplete LED group"
#endif
#define PC_PIN GPIO_25
#define PC_P25 (*(volatile uint32_t *)(uintptr_t)(SOC_AON_GPIO_REG_BASE + 25u*4u))
#define PC_OUT (1u << 1)
/* BK7258 AP gpio_struct.h: bit 0 is sampled input, bit 13 clears
 * interrupts, bits 14..31 are reserved. Only bits 1..12 are config. */
#define PC_CFG_MASK 0x1ffeu
#define PC_UNSAFE ((1u<<2)|(1u<<3)|(1u<<6)|(1u<<12))
#define PC_SLOTS (24u * 4u)
#define PC_MIN_NS 302u
#define PC_MAX_NS 328u
#define PC_MAX_SPIN 64u

static matrix_t panel={.layout=PC_LAYOUT,.brightness=PC_BRIGHTNESS};
static uint32_t wire[MATRIX_COUNT];
typedef void (*pc_shift_fn)(uint32_t, uint32_t, uint32_t, unsigned);
typedef struct { pc_shift_fn shift; unsigned spin; } pc_timing;

static uint32_t pc_low;
static uint32_t pc_bad_reg;
static const char *pc_bad_stage;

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

/* Four stores per bit: HLLL or HHLL. Extract the next GRB bit without
 * data-dependent branches. Place it on the GPIO output bit only.
 * For calibration both levels equal LOW and the GRB word is zero. */
#define PC_SLOT(value, pad) "str.w %[" #value "], [%[port]]\n\t" pad
#define PC_BIT(pad) \
    PC_SLOT(hi, pad) \
    "lsr.w %[tmp], %[data], #31\n\t" \
    "orr.w %[tmp], %[lo], %[tmp], lsl #1\n\t" \
    PC_SLOT(tmp, pad) PC_SLOT(lo, pad) \
    "lsl.w %[data], %[data], #1\n\t" \
    PC_SLOT(lo, pad)
#define PC_DELAY "mov.w %[tmp], %[spin]\n\t" \
                 "1: subs.n %[tmp], %[tmp], #1\n\t" "bne.n 1b\n\t"

#ifndef __IRAM_SEC
#define __IRAM_SEC
#endif
#define PC_WRITER(name, pad) \
    __IRAM_SEC __attribute__((noinline)) \
    static void name(uint32_t word, uint32_t high, uint32_t low, unsigned count) \
    { \
        uint32_t scratch; \
        __asm volatile( \
            ".balign 4\n\t.rept 24\n\t" PC_BIT(pad) ".endr\n\t" \
            : [tmp] "=&l"(scratch), [data] "+&r"(word) \
            : [port] "r"(&PC_P25), [hi] "r"(high), [lo] "r"(low), \
              [spin] "r"(count) \
            : "cc", "memory"); \
    }
PC_WRITER(pc_fast, "")
PC_WRITER(pc_pad4, ".rept 4\n\tnop\n\t.endr\n\t")
PC_WRITER(pc_pad8, ".rept 8\n\tnop\n\t.endr\n\t")
PC_WRITER(pc_spin, PC_DELAY)
#else
#include "../tests/mock_sdk.h"
#endif

static beken_thread_t pc_task;

static int pc_init(void)
{
    bk_err_t rc=bk_gpio_driver_init();
    if (rc!=BK_OK) return (int)rc;
    int unmap=(int)gpio_dev_unmap(PC_PIN);
    if (unmap!=BK_OK) { BK_LOGE(PC_TAG,"MATRIX3 unmap rc=%d\r\n",unmap);return unmap; }
    gpio_config_t cfg={.io_mode=GPIO_OUTPUT_ENABLE,.pull_mode=GPIO_PULL_DISABLE,
                       .func_mode=GPIO_SECOND_FUNC_DISABLE};
    rc=bk_gpio_set_config(PC_PIN,&cfg);
    if (rc!=BK_OK) return (int)rc;
    rc=bk_gpio_set_output_low(PC_PIN);
    if (rc!=BK_OK) return (int)rc;
    uint32_t reg=PC_P25;
    BK_LOGI(PC_TAG,"MATRIX3 GPIO unmap=%d cfg=0x%x\r\n",unmap,(unsigned)reg);
    /* Keep the output-only configuration throughout the test. */
    pc_low=reg & ~(1u|(1u<<13));
    if (reg & (PC_UNSAFE|PC_OUT)) {
        pc_bad_stage="init";
        pc_bad_reg=reg;
        return -25;
    }
    return 0;
}

/* Latch the first failing read, including inside the IRQ-masked check.
 * Report it after restoring interrupts. Never use the disabled input as
 * evidence of a voltage at the pad. */
static inline int pc_gpio_ready(const char *stage)
{
    if (pc_bad_stage) return 0;
    uint32_t reg=PC_P25;
    if (((reg ^ pc_low) & PC_CFG_MASK)==0) return 1;
    pc_bad_reg=reg;
    pc_bad_stage=stage;
    return 0;
}

/* Time many single-pixel writes with interrupts enabled and P25 held LOW.
 * This includes call overhead and is only an estimate of the slot width. */
static unsigned pc_measure(pc_timing mode, unsigned repeats)
{
    unsigned best=0;
    for (unsigned k=0;k<3;k++) {
        if (!pc_gpio_ready("measure")) return 0;
        mode.shift(0,pc_low,pc_low,mode.spin);
        uint64_t start=bk_aon_rtc_get_us();
        for (unsigned n=0;n<repeats;n++) mode.shift(0,pc_low,pc_low,mode.spin);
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
        if (!i) { BK_LOGI(PC_TAG,"MATRIX3 FAST slot=%u ns\r\n",ns); }
        if (!ns) return -10;
        if (!i && ns>PC_MAX_NS) return -11;
        if (pc_in_range(ns)) {
            BK_LOGI(PC_TAG,"MATRIX3 PAD n=%u slot=%u ns\r\n",4*i,ns);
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
    BK_LOGI(PC_TAG,"MATRIX3 SPIN n=%u slot=%u ns\r\n",mode->spin,ns);
    return pc_in_range(ns)?0:-13;
}

/* Four pixels take about 120 us. Leave the output LOW at every boundary.
 * The RTC can flag large interruptions, but cannot resolve individual bits.
 * Never resume a suspected split frame at the next LED. */
#ifndef PC_TEST
__IRAM_SEC
#endif
static int pc_stream(pc_timing mode)
{
    uint64_t stamp=bk_aon_rtc_get_us();
    const uint32_t hi=pc_low|PC_OUT;
    for (unsigned base=0;base<MATRIX_COUNT;base+=PC_GROUP) {
        uint32_t old=pc_mask();
        if (!pc_gpio_ready("send")) {
            pc_restore(old);
            return -25;
        }
        for (unsigned n=0;n<PC_GROUP;n++)
            mode.shift(wire[base+n],hi,pc_low,mode.spin);
        pc_write(pc_low);
        pc_restore(old);
        uint64_t now=bk_aon_rtc_get_us();
        if (now-stamp>PC_GROUP_LIMIT_US) return -15;
        stamp=now;
    }
    return 0;
}

static unsigned retries;
static int pc_present(pc_timing *mode)
{
    matrix_encode(&panel,wire);
    int rc=-10;
    for (unsigned attempt=0;attempt<5;attempt++) {
        if (attempt) ++retries;
        rtos_delay_milliseconds(2); /* reset/latch also before restarting at LED 1 */
        if (!mode->shift) {
            rc=pc_tune(mode);
            if (pc_bad_stage) return -25;
            if (rc) { mode->shift=NULL; continue; }
        }
        unsigned ns=pc_measure(*mode,64);
        if (pc_bad_stage) return -25;
        if (!pc_in_range(ns)) {
            rc=ns ? -14 : -10;
            mode->shift=NULL;
            continue;
        }
        rc=pc_stream(*mode);
        if (rc!=-15) return rc;
    }
    return rc;
}

/* The first three colors and the chase address physical LEDs directly,
 * independent of row/column order. Hold at the first two possible bends. */
static int pc_scan(pc_timing *mode)
{
    static const struct {const char *name; unsigned r,g,b;} test[]={
        {"CLEAR",0,0,0},{"RED",8,0,0},{"GREEN",0,8,0},{"BLUE",0,0,8},{"OFF",0,0,0}
    };
    matrix_clear(&panel);
    for (unsigned i=0;i<sizeof(test)/sizeof(test[0]);i++) {
        matrix_set_led(&panel,0,test[i].r,test[i].g,test[i].b);
        int rc=pc_present(mode);
        if (rc) return rc;
        BK_LOGI(PC_TAG,"MATRIX3 LED 1 %s\r\n",test[i].name);
        rtos_delay_milliseconds(1000);
    }
    for (unsigned n=1;n<=MATRIX_COUNT;n++) {
        int mark=n==1 || n==8 || n==9 || n==32 || n==33 || n==MATRIX_COUNT;
        matrix_clear(&panel);
        matrix_set_led(&panel,n-1,mark?8:0,mark?0:6,0);
        int rc=pc_present(mode);
        if (rc) return rc;
        if (mark || n%32==0) {
            BK_LOGI(PC_TAG,"MATRIX3 CHASE %u/256 retries=%u\r\n",n,retries);
        }
        rtos_delay_milliseconds(mark?900:65);
    }
    matrix_clear(&panel);
    return pc_present(mode);
}

static int pc_vote(int *voted)
{
    if (*voted) return 0;
    int rc=bk_pm_module_vote_cpu_freq(PM_DEV_ID_GPIO,PM_CPU_FRQ_320M);
    if (rc==BK_OK) {
        *voted=1;
        rtos_delay_milliseconds(20);
    }
    return rc;
}

static int pc_release(int *voted)
{
    if (!*voted) return 0;
    int rc=bk_pm_module_vote_cpu_freq(PM_DEV_ID_GPIO,PM_CPU_FRQ_DEFAULT);
    if (rc==BK_OK) *voted=0;
    else { BK_LOGE(PC_TAG,"MATRIX3 release rc=%d\r\n",rc); }
    return rc;
}

/* Demonstration only. No network, credentials, or assumed wall-clock time.
 * Measure elapsed time so rendering cost does not accumulate as clock drift. */
static int pc_demo(pc_timing *mode, int *voted)
{
    const uint64_t start=bk_aon_rtc_get_us();
    uint32_t previous=86400u;
    BK_LOGI(PC_TAG,"MATRIX3 DEMO 12:34 top-left layout=%u, no time sync\r\n",
            (unsigned)panel.layout);
    while (1) {
        uint64_t elapsed=(bk_aon_rtc_get_us()-start)/1000000u;
        unsigned now=(unsigned)((elapsed+12u*3600u+34u*60u)%86400u);
        if (previous!=now) {
            matrix_clock(&panel,now);
            int rc=pc_vote(voted);
            if (rc) return rc;
            rc=pc_present(mode);
            if (rc) return rc;
            rc=pc_release(voted);
            if (rc) return rc;
            if (previous/60u!=now/60u) {
                BK_LOGI(PC_TAG,"MATRIX3 HH=%u MM=%u retries=%u\r\n",
                        now/3600u,(now/60u)%60u,retries);
            }
            previous=now;
        }
        rtos_delay_milliseconds(50);
    }
}

static void pc_worker(void *arg)
{
    (void)arg;
    BK_LOGI(PC_TAG,"MATRIX3 START P25 32x8 GRB limit=%u budget=%u\r\n",
            MATRIX_MAX_LEVEL,MATRIX_BUDGET);
    pc_timing mode={0};
    int voted=0;
    int rc=pc_init();
    if (!rc) {
        rtos_delay_milliseconds(500);
        rc=pc_vote(&voted);
    }
    if (!rc) rc=pc_scan(&mode);
    if (!rc) rc=pc_demo(&mode,&voted);
    if (pc_bad_stage) {
        BK_LOGE(PC_TAG,"MATRIX3 GPIO mismatch stage=%s cfg=0x%x initial=0x%x\r\n",
                pc_bad_stage,(unsigned)pc_bad_reg,(unsigned)pc_low);
    }
    pc_release(&voted);
    BK_LOGE(PC_TAG,"MATRIX3 STOP code=%d retries=%u\r\n",rc,retries);
    rtos_delete_thread(NULL);
}

int main(void)
{
    bk_init();
    int rc=rtos_core0_create_thread(&pc_task,7,"matrix",pc_worker,4096,0);
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"MATRIX3 thread failed %d\r\n",rc);return 1; }
    return 0;
}
