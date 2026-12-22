/* BK7258 AP, P25 through U22 to the WS2812B DIN. The 24-bit writer
 * is calibrated at LOW. Local interrupts resume after the final pixel. */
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
#include <easyflash.h>
#endif

#include "control.h"
#include "clock_app.h"
#include "keys.h"
#include "weather_draw.h"

#define PC_TAG "matrix"
#define PC_LAYOUT COLUMN_SNAKE
#define PC_BRIGHTNESS 100u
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
/* Use the same AP instruction RAM as CLOCK7.1, including SMP builds.
 * Keep both buffers in normal zero-initialized RAM. */
#ifdef PC_TEST
#define PC_RAM_FN
#else
#define PC_RAM_FN __attribute__((section(".iram"),noinline,aligned(4)))
#endif
static uint32_t wire[MATRIX_COUNT];
static uint32_t edge_ticks[MATRIX_COUNT+1];
typedef uint32_t (*pc_shift_fn)(uint32_t, uint32_t, uint32_t, unsigned);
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

/* Same read-only LOAD and VAL registers as the SDK FreeRTOS CM33 port.
 * Never read CTRL (clears COUNTFLAG), reset VAL or change the RTOS tick. */
#define PC_TICK_LOAD (*(volatile const uint32_t *)(uintptr_t)0xe000e014u)
#define PC_TICK_PTR ((volatile const uint32_t *)(uintptr_t)0xe000e018u)
#define PC_DEMCR (*(volatile uint32_t *)(uintptr_t)0xe000edfcu)
#define PC_DWT_CTRL (*(volatile uint32_t *)(uintptr_t)0xe0001000u)
#define PC_CYCLE_PTR ((volatile const uint32_t *)(uintptr_t)0xe0001004u)
#define PC_SAMPLE(ptr) (*(ptr))
#define PC_SYNC() __asm volatile("dsb\n\tisb" ::: "memory")

/* Four peripheral accesses per bit. The 24th bit ends with a GPIO
 * read in place of the redundant fourth LOW store. The third store has
 * already driven LOW, so the guard does not add a fifth bus access
 * between pixels. Return the sample in the consumed data register.
 * Extract the next GRB bit without data-dependent branches.
 * Place it on the GPIO output bit only.
 * For calibration both levels equal LOW and the GRB word is zero. */
#define PC_SLOT(value, pad) "str.w %[" #value "], [%[port]]\n\t" pad
/* Prepare the second level before the rising edge. The zero-pad path
 * now has consecutive stores up to and including the falling edge. */
#define PC_BIT_HEAD(pad) \
    "lsr.w %[symbol], %[data], #31\n\t" \
    "orr.w %[symbol], %[lo], %[symbol], lsl #1\n\t" \
    PC_SLOT(hi, pad) PC_SLOT(symbol, pad) PC_SLOT(lo, pad)
#define PC_BIT(pad) PC_BIT_HEAD(pad) \
    "lsl.w %[data], %[data], #1\n\t" \
    PC_SLOT(lo, pad)
#define PC_DELAY "mov.w %[tmp], %[spin]\n\t" \
                 "1: subs.n %[tmp], %[tmp], #1\n\t" "bne.n 1b\n\t"

#define PC_WRITER(name, pad) \
    PC_RAM_FN \
    static uint32_t name(uint32_t word, uint32_t high, uint32_t low, unsigned count) \
    { \
        uint32_t scratch,symbol; \
        __asm volatile( \
            ".balign 4\n\t.rept 23\n\t" PC_BIT(pad) ".endr\n\t" \
            PC_BIT_HEAD(pad) "ldr.w %[data], [%[port]]\n\t" pad \
            : [tmp] "=&l"(scratch), [symbol] "=&r"(symbol), [data] "+&r"(word) \
            : [port] "r"(&PC_P25), [hi] "r"(high), [lo] "r"(low), \
              [spin] "r"(count) \
            : "cc", "memory"); \
        return word; \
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
    if (unmap!=BK_OK) { BK_LOGE(PC_TAG,"CLOCK5.2 unmap rc=%d\r\n",unmap);return unmap; }
    gpio_config_t cfg={.io_mode=GPIO_OUTPUT_ENABLE,.pull_mode=GPIO_PULL_DISABLE,
                       .func_mode=GPIO_SECOND_FUNC_DISABLE};
    rc=bk_gpio_set_config(PC_PIN,&cfg);
    if (rc!=BK_OK) return (int)rc;
    rc=bk_gpio_set_output_low(PC_PIN);
    if (rc!=BK_OK) return (int)rc;
    uint32_t reg=PC_P25;
    BK_LOGI(PC_TAG,"CLOCK5.2 GPIO unmap=%d cfg=0x%x\r\n",unmap,(unsigned)reg);
    /* Keep the output-only configuration throughout the test. */
    pc_low=reg & ~(1u|(1u<<13));
    if (reg & (PC_UNSAFE|PC_OUT)) {
        pc_bad_stage="init";
        pc_bad_reg=reg;
        return -25;
    }
    return 0;
}

/* Latch a configuration fault. The disabled input cannot establish
 * the voltage at the pad. */
static inline int pc_gpio_ready(const char *stage)
{
    if (pc_bad_stage) return 0;
    uint32_t reg=PC_P25;
    if (((reg ^ pc_low) & PC_CFG_MASK)==0) return 1;
    pc_bad_reg=reg;
    pc_bad_stage=stage;
    return 0;
}

static int pc_in_range(unsigned ns)
{
    return ns>=PC_MIN_NS && ns<=PC_MAX_NS;
}

static struct {
    unsigned tx,rejected,replayed,outliers,slot,last_us;
    unsigned post,probed,spikes,peak_ns,peak_pixel;
    unsigned systick_period,cycles,unavailable,invalid,drift,reference_us;
    unsigned holdoff,skipped;
    unsigned long_frames,long_replays,second_replays,second_wait,tail_long;
    uint64_t next_log;
} led_stats;

/* Calibration runs with interrupts enabled and the pin held LOW.
 * A single fast outlier must not hide two slow samples. Zero is invalid. */
static unsigned pc_measure(pc_timing mode,unsigned repeats,unsigned *good)
{
    unsigned samples[3]={0},valid=0;
    *good=0;
    for (unsigned k=0;k<3;k++) {
        if (!pc_gpio_ready("measure")) return 0;
        mode.shift(0,pc_low,pc_low,mode.spin);
        uint64_t start=bk_aon_rtc_get_us();
        for (unsigned n=0;n<repeats;n++) mode.shift(0,pc_low,pc_low,mode.spin);
        uint64_t us=bk_aon_rtc_get_us()-start;
        if (us<50u || us>100000u) continue;
        unsigned slots=repeats*PC_SLOTS;
        unsigned ns=((unsigned)us*1000u+slots/2u)/slots;
        if (pc_in_range(ns)) ++*good;
        unsigned i=valid++;
        while (i && ns<samples[i-1]) {
            samples[i]=samples[i-1];
            i--;
        }
        samples[i]=ns;
    }
    return valid>=2 ? samples[1] : 0;
}

static int pc_tune(pc_timing *mode)
{
    static const pc_shift_fn fixed[]={pc_fast,pc_pad4,pc_pad8};
    unsigned ns=0,good=0;
    for (unsigned i=0;i<sizeof(fixed)/sizeof(fixed[0]);i++) {
        *mode=(pc_timing){fixed[i],0};
        ns=pc_measure(*mode,96,&good);
        if (!i) { BK_LOGI(PC_TAG,"CLOCK5.2 FAST slot=%u ns\r\n",ns); }
        if (!ns) return -10;
        if (!i && ns>PC_MAX_NS) return -11;
        if (pc_in_range(ns)) {
            BK_LOGI(PC_TAG,"CLOCK5.2 PAD n=%u slot=%u ns\r\n",4*i,ns);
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
        ns=pc_measure(*mode,64,&good);
        if (!ns) return -10;
        if (pc_in_range(ns)) break;
        if (ns<PC_MIN_NS) left=mid+1;
        else right=mid-1;
    }
    BK_LOGI(PC_TAG,"CLOCK5.2 SPIN n=%u slot=%u ns\r\n",mode->spin,ns);
    return pc_in_range(ns)?0:-13;
}

/* BK7258 AP defaults to CONFIG_SYSTICK_32K. At that rate a pixel
 * spans about one tick. Try the CM33 cycle counter instead, without
 * resetting it or changing SysTick, RTOS timekeeping or watchpoints.
 * Both setup and teardown run on the transmitting core with IRQs masked. */
#define PC_TRACE_EN (1u<<24)
#define PC_NO_CYC (1u<<25)
#define PC_CYC_EN 1u
typedef struct {
    uint64_t begin,end;
    uint32_t period;
    unsigned cycles,restore_trace,restore_cycles;
} pc_window;

static inline void pc_counter_start(pc_window *w)
{
    w->period=PC_TICK_LOAD+1u;
    w->cycles=w->restore_trace=w->restore_cycles=0;
#if !defined(CONFIG_SYSTICK_32K) || !CONFIG_SYSTICK_32K
    if (w->period>=2048u) return;
#endif
    if (!(PC_DEMCR & PC_TRACE_EN)) {
        PC_DEMCR |= PC_TRACE_EN;
        PC_SYNC();
        if (!(PC_DEMCR & PC_TRACE_EN)) return;
        w->restore_trace=1;
    }
    if (PC_DWT_CTRL & PC_NO_CYC) return;
    if (!(PC_DWT_CTRL & PC_CYC_EN)) {
        PC_DWT_CTRL |= PC_CYC_EN;
        PC_SYNC();
        w->restore_cycles=1;
    }
    if (PC_DWT_CTRL & PC_CYC_EN) w->cycles=1;
}

static inline void pc_counter_stop(pc_window *w)
{
    if (w->restore_cycles) PC_DWT_CTRL &= ~PC_CYC_EN;
    if (w->restore_trace) PC_DEMCR &= ~PC_TRACE_EN;
    if (w->restore_cycles || w->restore_trace) PC_SYNC();
    if (PC_TICK_LOAD+1u!=w->period) w->period=0;
#if defined(CONFIG_SYSTICK_32K) && CONFIG_SYSTICK_32K
    /* A long tickless reload does not make the slow clock usable. */
    if (!w->cycles && w->period>=2048u) w->period=0;
#endif
}

/* Select one register before the first edge. Each inter-pixel gap
 * contains a single read, no timer polling or logging. */
PC_RAM_FN
static int pc_stream(pc_timing mode,pc_window *window)
{
    const uint32_t hi=pc_low|PC_OUT;
    uint32_t old=pc_mask();
    pc_counter_start(window);
    volatile const uint32_t *counter=window->cycles ? PC_CYCLE_PTR : PC_TICK_PTR;
    window->begin=bk_aon_rtc_get_us();
    uint32_t reg=PC_P25;
    edge_ticks[0]=PC_SAMPLE(counter);
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        if ((reg^pc_low)&PC_CFG_MASK) break;
        reg=mode.shift(wire[i],hi,pc_low,mode.spin);
        edge_ticks[i+1]=PC_SAMPLE(counter);
    }
    if ((reg^pc_low)&PC_CFG_MASK) {
        pc_counter_stop(window);
        pc_restore(old);
        pc_bad_reg=reg;
        pc_bad_stage="send";
        return -25;
    }
    pc_write(pc_low);
    window->end=bk_aon_rtc_get_us();
    pc_counter_stop(window);
    pc_restore(old);
    return 0;
}

/* One nominal WS2812 bit time. Classify the whole pixel's excess,
 * not the width or the voltage of any individual pulse. */
#define PC_LONG_NS 1250u
enum { PC_NORMAL=0, PC_JITTER, PC_LONG_DELAY };

/* Unsigned subtraction handles CYCCNT wrap. The SysTick down-counter
 * reloads at its own period. Reject stopped, coarse or inconsistent
 * samples before computing the peak against the other 255 pixels. */
static unsigned pc_pixel_delay(const pc_window *w,unsigned elapsed_us)
{
    unsigned period=w->period;
    led_stats.systick_period=period;
    if (!w->cycles && period<2048u) {
        ++led_stats.unavailable;
        return 0;
    }
    if (!elapsed_us || elapsed_us>20000u) goto invalid;
    unsigned total=0,peak=0,pos=0;
    for (unsigned i=0;i<MATRIX_COUNT;i++) {
        uint32_t a=edge_ticks[i],b=edge_ticks[i+1],delta;
        if (w->cycles) delta=b-a;
        else {
            if (a>=period || b>=period) goto invalid;
            delta=(a>=b) ? a-b : a+period-b;
        }
        if (!delta || delta>65535u) goto invalid;
        total+=delta;
        if (delta>peak) { peak=delta; pos=i; }
    }
    unsigned mean=(total-peak)/(MATRIX_COUNT-1u);
    if (mean<512u || (!w->cycles && mean>period/3u)) goto invalid;
    ++led_stats.probed;
    led_stats.cycles+=w->cycles;
    unsigned excess=(unsigned)(((uint64_t)(peak-mean)*elapsed_us*1000u)/total);
    if (excess>led_stats.peak_ns) {
        led_stats.peak_ns=excess;
        led_stats.peak_pixel=pos;
    }
    /* This is a timing heuristic, not a measurement of the DIN voltage. */
    if (excess<250u) return PC_NORMAL;
    ++led_stats.spikes;
    return excess>=PC_LONG_NS ? PC_LONG_DELAY : PC_JITTER;
invalid:
    ++led_stats.invalid;
    return 0;
}

/* At 32 kHz the RTC quantizes a frame by about 31 us. Compare with
 * the previous in-range frame, tolerating two ticks plus rounding.
 * Rebase after a step so a sustained rate change cannot cause a replay
 * on every frame. Never let a gross outlier become the reference. */
static unsigned pc_frame_drift(unsigned us)
{
    unsigned ref=led_stats.reference_us;
    led_stats.reference_us=us;
    if (!ref || (us<=ref+64u && ref<=us+64u)) return 0;
    ++led_stats.drift;
    return 1;
}

static unsigned retries,rotation;
static int pc_present(pc_timing *mode,const pc_drawing *drawing)
{
    if (drawing) {
        pc_encode_drawing(&panel,drawing,wire);
        /* Permute complete GRB bytes without changing the power budget. */
        for (unsigned j=0;j<rotation;j++)
            for (unsigned i=0;i<MATRIX_COUNT;i++)
                wire[i]=(wire[i]<<8)|((wire[i]>>16)&0xff00u);
    } else matrix_encode(&panel,wire);
    int rc=-10;
    unsigned replay=0,good=0,last_long=0;
    for (unsigned attempt=0;attempt<5;attempt++) {
        if (attempt) ++retries;
        rtos_delay_milliseconds(2); /* reset/latch also before restarting at LED 1 */
        if (!mode->shift) {
            rc=pc_tune(mode);
            if (pc_bad_stage) return -25;
            if (rc) { ++led_stats.rejected; mode->shift=NULL; continue; }
        }
        unsigned ns=pc_measure(*mode,64,&good);
        if (pc_bad_stage) return -25;
        led_stats.slot=ns;
        if (good<2 || !pc_in_range(ns)) {
            ++led_stats.rejected;
            rc=ns ? -14 : -10;
            mode->shift=NULL;
            continue;
        }
        pc_window window;
        rc=pc_stream(*mode,&window);
        if (rc) return rc;
        uint64_t after=bk_aon_rtc_get_us();
        uint64_t elapsed=window.end-window.begin;
        ++led_stats.tx;
        led_stats.last_us=(unsigned)elapsed;
        if (replay) ++led_stats.replayed;
        if (replay==2) {
            ++led_stats.second_replays;
            led_stats.second_wait=8;
        } else if (!replay && led_stats.second_wait) {
            --led_stats.second_wait;
        }
        if (after>=window.end && after-window.end>=300u) ++led_stats.post;
        /* Calibration windows run with interrupts enabled. Avoid comparing
         * one potentially preempted sample directly to the protected run. */
        unsigned min_us=PC_MIN_NS*PC_SLOTS*MATRIX_COUNT/1000u;
        unsigned max_us=PC_MAX_NS*PC_SLOTS*MATRIX_COUNT/1000u;
        int outlier=elapsed<min_us-64u || elapsed>max_us+64u;
        if (outlier) ++led_stats.outliers;
        unsigned spike=pc_pixel_delay(&window,led_stats.last_us);
        unsigned drift=!outlier && pc_frame_drift(led_stats.last_us);
        last_long=(spike==PC_LONG_DELAY);
        if (last_long) {
            ++led_stats.long_frames;
            if (replay) ++led_stats.long_replays;
        }
        /* Only small spikes may be skipped. Never let the eight-update
         * holdoff suppress the first correction of a long stall. */
        if (replay && spike) led_stats.holdoff=8;
        if (!replay && led_stats.holdoff) {
            --led_stats.holdoff;
            if (spike==PC_JITTER && !outlier && !drift) {
                ++led_stats.skipped;
                return 0;
            }
        }
        if (!outlier && !spike && !drift) return 0;
        /* If the correction itself has a long stall, allow one rescue
         * frame, at most once per eight primary updates. Reuse the same
         * encoded pixels, latch gap, preflight and five-attempt limit. */
        if (attempt==4 || replay==2 ||
            (replay && (!last_long || led_stats.second_wait))) {
            led_stats.tail_long+=last_long;
            return 0;
        }
        ++replay;
        rc=-14;
    }
    /* Preflight can exhaust the remaining attempts before a resend. */
    led_stats.tail_long+=last_long;
    return rc;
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
    else { BK_LOGE(PC_TAG,"CLOCK5.2 release rc=%d\r\n",rc); }
    return rc;
}

static void pc_led_report(uint64_t now)
{
    if (!led_stats.next_log) led_stats.next_log=now+10000000u;
    if (now<led_stats.next_log) return;
    led_stats.next_log=now+60000000u;
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " LED tx=%u reject=%u outlier=%u replay=%u slot_ns=%u frame_us=%u\r\n",
            led_stats.tx,led_stats.rejected,led_stats.outliers,led_stats.replayed,
            led_stats.slot,led_stats.last_us);
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " TIMING post=%u probe=%u spike=%u peak_ns=%u index=%u\r\n",
            led_stats.post,led_stats.probed,led_stats.spikes,led_stats.peak_ns,led_stats.peak_pixel);
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " TIMER period=%u dwt=%u unavailable=%u invalid=%u drift=%u skipped=%u\r\n",
            led_stats.systick_period,led_stats.cycles,led_stats.unavailable,
            led_stats.invalid,led_stats.drift,led_stats.skipped);
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " RECOVERY long=%u replay_long=%u second=%u tail_long=%u\r\n",
            led_stats.long_frames,led_stats.long_replays,led_stats.second_replays,led_stats.tail_long);
    led_stats.peak_ns=led_stats.peak_pixel=0;
}

static unsigned brightness=PC_BRIGHTNESS;
static const pixel_rgb tints[]={
    {0,2,4},{4,0,0},{4,2,0},{0,4,0},{0,0,4},{3,0,4},{4,4,4}
};
#define TINT_COUNT (sizeof(tints)/sizeof(tints[0]))
#define UI_ENV "pc_ui_v2"

typedef struct { uint8_t version,font,tint,level,h12,blink; } pc_options;
static pc_options options={2,FONT_CLASSIC,0,3,0,1};
static pc_options saved_options;
static uint64_t save_due;
static enum pc_mode page_mode=PC_CLOCK;
static unsigned asleep,save_failed;

static const char *const art_keys[PC_ART_SLOTS]={"pc_art1_v1","pc_art2_v1","pc_art3_v1"};
#define BOOT_ENV "pc_boot_v2"
static pc_art album[PC_ART_SLOTS];
static uint8_t boot_id,boot_effect;

static int pc_has_intro(unsigned id)
{
    return id<=PC_INTRO_PRESETS ||
           (id<=PC_INTRO_MAX && album[id-PC_INTRO_PRESETS-1].version==1);
}

static void pc_load_art(void)
{
    size_t n=0;
    for (unsigned i=0;i<PC_ART_SLOTS;i++) {
        pc_art *a=album+i;
        if (ef_get_env_blob(art_keys[i],a,sizeof(*a),&n)!=sizeof(*a) ||
            n!=sizeof(*a) || !pc_art_valid(a)) memset(a,0,sizeof(*a));
    }
    uint8_t saved[2];
    if (ef_get_env_blob(BOOT_ENV,saved,sizeof(saved),&n)==sizeof(saved) &&
        n==sizeof(saved) && saved[0]<=PC_INTRO_MAX && saved[1]<PC_EFFECT_COUNT) {
        boot_id=pc_has_intro(saved[0]) ? saved[0] : 0;
        boot_effect=saved[1];
    } else {
        /* Leave the V8.2 key intact. No writes during upgrade or boot. */
        uint8_t id=0;
        if (ef_get_env_blob("pc_boot_v1",&id,1,&n)!=1 || n!=1) id=2;
        boot_id=pc_has_intro(id) ? id : 0;
        boot_effect=pc_default_effect(boot_id);
    }
}

/* The display task is the sole writer. Keep the old RAM snapshot until
 * readback succeeds, and never rewrite flash for an unchanged drawing. */
static void pc_save_art(unsigned slot,const char *pixels)
{
    if (slot>=PC_ART_SLOTS || (!pixels && boot_id==PC_INTRO_PRESETS+1+slot)) return;
    pc_art next={0},check;
    if (pixels && !pc_pack_art(&next,pixels)) return;
    if (!memcmp(&next,album+slot,sizeof(next))) return;
    size_t n=0;
    if (ef_set_env_blob(art_keys[slot],&next,sizeof(next))==EF_NO_ERR &&
        ef_get_env_blob(art_keys[slot],&check,sizeof(check),&n)==sizeof(check) &&
        n==sizeof(check) && !memcmp(&next,&check,sizeof(next))) {
        album[slot]=next;
        BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " art slot=%u saved=%u\r\n",slot+1,next.version);
    } else {
        BK_LOGW(PC_TAG,"CLOCK" PC_VERSION " art save failed slot=%u\r\n",slot+1);
    }
}

static void pc_set_boot(unsigned id,unsigned effect)
{
    if ((id==boot_id && effect==boot_effect) || !pc_has_intro(id) ||
        effect>=PC_EFFECT_COUNT) return;
    uint8_t next[2]={(uint8_t)id,(uint8_t)effect},check[2];
    size_t n=0;
    if (ef_set_env_blob(BOOT_ENV,next,sizeof(next))==EF_NO_ERR &&
        ef_get_env_blob(BOOT_ENV,check,sizeof(check),&n)==sizeof(check) &&
        n==sizeof(check) && !memcmp(check,next,sizeof(next))) {
        boot_id=next[0];
        boot_effect=next[1];
        BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " boot saved=%u effect=%u\r\n",id,effect);
    } else {
        BK_LOGW(PC_TAG,"CLOCK" PC_VERSION " boot save failed\r\n");
    }
}

static void pc_show_intro(unsigned id,unsigned effect)
{
    if (!id || asleep || !pc_has_intro(id) || effect>=PC_EFFECT_COUNT) return;
    pc_canvas_intro(id,effect,id>PC_INTRO_PRESETS ? album+(id-PC_INTRO_PRESETS-1) : NULL);
}

#define PLAN_ENV "pc_sleep_v1"
static pc_schedule daily;
static enum { PLAN_IDLE, PLAN_AWAKE, PLAN_ASLEEP } plan_phase;

static void pc_load_plan(void)
{
    pc_schedule stored_plan;
    size_t n=0;
    daily=(pc_schedule){1,0,23,0,7,0};
    if (ef_get_env_blob(PLAN_ENV,&stored_plan,sizeof(stored_plan),&n)==sizeof(stored_plan) &&
        n==sizeof(stored_plan) && pc_valid_plan(stored_plan)) daily=stored_plan;
    plan_phase=PLAN_IDLE;
}

/* Acknowledge only the configuration read back from flash. Repeated HTTP
 * requests do not reset a manual override or cause another flash write. */
static void pc_store_plan(pc_schedule plan)
{
    if (!pc_valid_plan(plan) || !memcmp(&plan,&daily,sizeof(plan))) return;
    pc_schedule check;
    size_t n=0;
    if (ef_set_env_blob(PLAN_ENV,&plan,sizeof(plan))!=EF_NO_ERR ||
        ef_get_env_blob(PLAN_ENV,&check,sizeof(check),&n)!=sizeof(check) ||
        n!=sizeof(check) || memcmp(&plan,&check,sizeof(plan))) {
        BK_LOGW(PC_TAG,"CLOCK" PC_VERSION " schedule save failed\r\n");
        return;
    }
    if (!plan.enabled && plan_phase==PLAN_ASLEEP) asleep=0;
    daily=plan;
    plan_phase=PLAN_IDLE;
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " schedule saved enabled=%u off=%02u:%02u wake=%02u:%02u\r\n",
            daily.enabled,daily.off_h,daily.off_m,daily.wake_h,daily.wake_m);
}

/* now is already UTC+8. Act only when entering a new interval, so a
 * manual KEY3 or web power change survives the next 20 ms display tick. */
static void pc_run_plan(unsigned now,enum pc_status status)
{
    if (!daily.enabled || now==PC_UNSYNCED || status==PC_SETUP) {
        plan_phase=PLAN_IDLE;
        return;
    }
    unsigned m=now/60u, off=pc_off_minute(daily), wake=pc_wake_minute(daily);
    unsigned dark=off<wake ? (m>=off && m<wake) : (m>=off || m<wake);
    if (plan_phase==(dark ? PLAN_ASLEEP : PLAN_AWAKE)) return;
    plan_phase=dark ? PLAN_ASLEEP : PLAN_AWAKE;
    asleep=dark;
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " schedule %s %02u:%02u\r\n",
            dark ? "off" : "wake",m/60u,m%60u);
}

void pc_set_brightness(unsigned percent)
{
    __atomic_store_n(&brightness,percent>100u ? 100u : percent,__ATOMIC_RELAXED);
}

static int pc_valid_style(const pc_options *v)
{
    return v->font<FONT_COUNT && v->tint<TINT_COUNT && v->level<4;
}

static void pc_load_options(void)
{
    pc_options v={0};
    size_t n=0;
    options=(pc_options){2,FONT_CLASSIC,0,3,0,1};
    if (ef_get_env_blob(UI_ENV,&v,sizeof(v),&n)==sizeof(v) && n==sizeof(v) &&
        v.version==2 && pc_valid_style(&v) && v.h12<=1 && v.blink<=1) {
        options=v;
    } else {
        /* Reuse the original four bytes without modifying the legacy key. */
        if (ef_get_env_blob("pc_ui_v1",&v,4,&n)==4 && n==4 &&
            v.version==1 && pc_valid_style(&v)) {
            options.font=v.font;
            options.tint=v.tint;
            options.level=v.level;
        }
    }
    saved_options=options;
    pc_set_brightness(25u*(options.level+1u));
}

static void pc_schedule_save(uint64_t now)
{
    save_failed=0;
    save_due=memcmp(&options,&saved_options,sizeof(options)) ? now+2000000u : 0;
}

/* Batch rapid taps. Only touch flash between complete LED frames. */
static void pc_save_options(uint64_t now)
{
    if (!save_due || now<save_due) return;
    save_due=0;
    pc_options check;
    size_t n=0;
    if (ef_set_env_blob(UI_ENV,&options,sizeof(options))==EF_NO_ERR &&
        ef_get_env_blob(UI_ENV,&check,sizeof(check),&n)==sizeof(check) &&
        n==sizeof(check) && !memcmp(&options,&check,sizeof(options))) {
        saved_options=options;
        save_failed=0;
        BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " settings saved\r\n");
    } else {
        save_failed=1;
        BK_LOGW(PC_TAG,"CLOCK" PC_VERSION " settings save failed\r\n");
    }
}

static void pc_render(unsigned sec,enum pc_status status,unsigned mmdd)
{
    int date_mode=page_mode==PC_DATE;
    if (status==PC_SETUP) {
        static const uint8_t ap[]={0x7e,9,9,9,0x7e,0,0,0x7f,9,9,9,6};
        matrix_clear(&panel);
        for (unsigned x=0;x<sizeof(ap);x++)
            for (unsigned y=0;y<7;y++)
                if (ap[x]&(1u<<y)) set_pixel(&panel,10+x,y,4,2,0);
        return;
    }
    if (sec==PC_UNSYNCED) {
        static const unsigned x0[]={2,8,19,25};
        matrix_clear(&panel);
        for (unsigned i=0;i<4;i++)
            for (unsigned x=1;x<4;x++) set_pixel(&panel,x0[i]+x,3,0,2,4);
        if (!date_mode) {
            set_pixel(&panel,15,2,4,1,0);
            set_pixel(&panel,15,4,4,1,0);
        }
    } else if (date_mode) {
        matrix_pair(&panel,mmdd/100,mmdd%100,(clock_font)options.font);
    } else {
        if (options.h12) sec=((sec/3600u+11u)%12u+1u)*3600u+sec%3600u;
        matrix_clock(&panel,sec,(clock_font)options.font);
        if (!options.blink) panel.hide_colon=0;
    }
    if (date_mode)
        for (unsigned x=15;x<=16;x++) set_pixel(&panel,x,3,4,1,0);
    if (options.tint) {
        for (unsigned i=0;i<MATRIX_COUNT;i++)
            if (panel.pixels[i].b) panel.pixels[i]=tints[options.tint];
    }
    if (status==PC_JOINING) set_pixel(&panel,31,7,5,1,0);
    if (status==PC_WAIT_NTP) set_pixel(&panel,31,7,0,0,5);
}

static int pc_action(unsigned key,pc_gesture action,enum pc_status status,
                     const pc_view *view,uint64_t now)
{
    if (action==PC_KEY_NONE) return 0;
    if (status==PC_SETUP) {
        if (key==1) pc_cancel_setup();
        return 0;
    }
    if (asleep && !(key==3 && action==PC_KEY_HOLD)) return 0;
    BK_LOGI(PC_TAG,"CLOCK7 KEY%u action=%u\r\n",key,(unsigned)action);
    if (key==1) {
        if (action!=PC_KEY_TAP || view->animated) {
            page_mode=PC_CLOCK;
            pc_canvas_clock();
            if (action==PC_KEY_HOLD) pc_request_setup();
        } else if (view->ceiling) {
            pc_canvas_preset(1,0);
        } else if (page_mode==PC_WEATHER_MODE) {
            pc_canvas_preset(0,0);
        } else {
            page_mode=page_mode==PC_DATE ? PC_WEATHER_MODE : PC_DATE;
        }
    } else if (key==2) {
        if (page_mode==PC_WEATHER_MODE && !view->ceiling) return 0;
        if (action==PC_KEY_HOLD) {
            if (view->animated) pc_canvas_pause();
            return 0; /* Freeze the latched frame without another transmission. */
        } else if (view->ceiling) {
            if (action==PC_KEY_DOUBLE) rotation=(rotation+1)%3;
            else pc_canvas_preset(view->animated,view->preset);
        } else {
            if (action==PC_KEY_DOUBLE) options.tint=(options.tint+1)%TINT_COUNT;
            else options.font=(options.font+1)%FONT_COUNT;
            pc_schedule_save(now);
        }
    } else if (action==PC_KEY_HOLD) {
        asleep=!asleep;
    } else if (action==PC_KEY_TAP) {
        options.level=(options.level+1)%4;
        pc_set_brightness(25u*(options.level+1u));
        pc_schedule_save(now);
        BK_LOGI(PC_TAG,"CLOCK7 brightness=%u%%\r\n",25u*(options.level+1u));
    }
    return 1;
}

static int pc_poll_keys(enum pc_status status,const pc_view *view,uint64_t now)
{
    static pc_button keys[3];
    static unsigned configured[3],was_setup;
    static const unsigned pins[]={GPIO_22,GPIO_23,GPIO_24};
    unsigned setup=status==PC_SETUP;
    if (setup!=was_setup) {
        memset(keys,0,sizeof(keys));
        was_setup=setup;
        if (setup) { asleep=0; page_mode=PC_CLOCK; }
    }
    int changed=0;
    for (unsigned i=0;i<(setup ? 1u : 3u);i++) {
        if (!configured[i]) {
            gpio_config_t cfg={.io_mode=GPIO_INPUT_ENABLE,.pull_mode=GPIO_PULL_UP_EN,
                               .func_mode=GPIO_SECOND_FUNC_DISABLE};
            int rc=gpio_dev_unmap(pins[i]);
            if (rc==BK_OK || rc==BK_ERR_GPIOS_MAP_NONE) rc=bk_gpio_set_config(pins[i],&cfg);
            configured[i]=rc==BK_OK ? 1u : 2u;
            if (rc!=BK_OK) BK_LOGW(PC_TAG,"CLOCK7 key P%u config failed rc=%d\r\n",pins[i],rc);
        }
        if (configured[i]!=1) continue;
        pc_gesture action=pc_gesture_read(&keys[i],!bk_gpio_get_input(pins[i]),
                                          !setup && i<2,now);
        changed|=pc_action(i+1,action,status,view,now);
    }
    return changed;
}

/* Only the display task changes options, including requests from the LAN. */
static int pc_apply_command(pc_command cmd,const pc_view *view,uint64_t rtc)
{
    switch (cmd.field) {
    case PC_FONT: options.font=cmd.value; break;
    case PC_TINT: options.tint=cmd.value; break;
    case PC_H12: options.h12=cmd.value; break;
    case PC_BLINK: options.blink=cmd.value; break;
    case PC_LEVEL:
        options.level=cmd.value;
        pc_set_brightness(25u*(options.level+1u));
        break;
    case PC_WEATHER: wx_save(cmd.pixels); return 0;
    case PC_STORE: pc_save_art(cmd.value,cmd.pixels); return 0;
    case PC_ERASE: pc_save_art(cmd.value,NULL); return 0;
    case PC_BOOT: pc_set_boot(cmd.value,cmd.effect); return 0;
    case PC_INTRO: pc_show_intro(cmd.value,cmd.effect); return 0;
    case PC_SCHEDULE: pc_store_plan(cmd.plan); return 0;
    case PC_POWER: asleep=!cmd.value; return 1;
    case PC_MODE:
        if (cmd.value==PC_CLOCK || cmd.value==PC_DATE || cmd.value==PC_WEATHER_MODE) pc_canvas_clock();
        else pc_canvas_preset(cmd.value==PC_MOTION,0);
        return 1;
    case PC_NEXT:
        if (view->ceiling) pc_canvas_preset(view->animated,view->preset);
        return 0;
    case PC_PAUSE:
        if (view->animated && view->paused!=cmd.value) pc_canvas_pause();
        return 0;
    default: return 0;
    }
    pc_schedule_save(rtc);
    return cmd.field==PC_LEVEL || !view->ceiling;
}

static unsigned weather_frame;
static void pc_report_ui(const pc_view *view,int sent)
{
    pc_state state={
        .boot=boot_id,.effect=boot_effect,.intro=view->intro,.weather=!!weather_frame,
        .timer=daily.enabled,.off=pc_off_minute(daily),.wake=pc_wake_minute(daily),
        .font=options.font,.tint=options.tint,.level=options.level,
        .h12=options.h12,.blink=options.blink,.power=!asleep,
        .mode=view->ceiling ? (view->animated ? PC_MOTION : PC_STILL) :
              page_mode,
        .preset=view->preset,.paused=view->paused,
        .save=save_failed ? 2u : save_due ? 1u : 0u
    };
    for (unsigned k=0;k<PC_ART_SLOTS;k++)
        if (album[k].version) state.filled|=1u<<k;
    pc_web_report(&state,sent ? wire : NULL,panel.layout,album);
}

/* Never play a late intro over a user command or after leaving AP mode.
 * A device with a daily schedule must know the local time first. */
static void pc_step_intro(unsigned *pending,const pc_view *view,enum pc_status status,
                          int has_time,int cancelled)
{
    if (asleep || status==PC_SETUP) {
        *pending=0;
        if (view->intro) pc_cancel_intro();
        return;
    }
    if (cancelled || view->revision) *pending=0;
    if (*pending && (!daily.enabled || has_time)) {
        pc_show_intro(*pending,boot_effect);
        *pending=0;
    }
}

static int pc_display(pc_timing *mode, int *voted)
{
    uint32_t previous=PC_UNSYNCED+60u;
    enum pc_status old_status=PC_JOINING;
    pc_view view={0};
    unsigned last_date=0,pending_intro=boot_id;
    uint64_t weather_start=0;
    unsigned last_quality=0;
    wx_sample last_weather={0};
    uint64_t intro_deadline=bk_aon_rtc_get_us()+15000000u;
    int retry=0;
    while (1) {
        uint64_t sample=pc_time_sample();
        uint64_t rtc=bk_aon_rtc_get_us();
        unsigned now=pc_local_seconds(sample,rtc);
        enum pc_status status=pc_network_status();
        unsigned revision=view.revision;
        pc_run_plan(now,status);
        int key_changed=pc_poll_keys(status,&view,rtc);
        pc_command command=pc_web_take();
        if (status!=PC_SETUP) key_changed|=pc_apply_command(command,&view,rtc);
        if (command.field==PC_SCHEDULE) pc_run_plan(now,status);
        pc_step_intro(&pending_intro,&view,status,sample!=0,
                      key_changed || command.field || rtc>=intro_deadline);
        pc_save_options(rtc);
        unsigned was_paused=view.paused;
        int image_changed=pc_canvas_read(&view);
        if (view.animated && view.paused!=was_paused)
            BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " ANIM paused=%u tx=%u\r\n",view.paused,led_stats.tx);
        if (revision!=view.revision) { page_mode=PC_CLOCK; rotation=0; }
        if (command.field==PC_MODE && status!=PC_SETUP && !view.ceiling)
            page_mode=(enum pc_mode)command.value;
        int date_mode=page_mode==PC_DATE;
        int show_image=view.ceiling && status!=PC_SETUP;
        unsigned level=__atomic_load_n(&brightness,__ATOMIC_RELAXED);
        if (show_image) level=(level*view.ceiling+99u)/100u;
        if (asleep) level=0;
        wx_state weather;
        wx_read(&weather);
        unsigned quality=wx_quality(&weather,wx_utc(sample,rtc),status);
        int manual=level && page_mode==PC_WEATHER_MODE && !show_image && status!=PC_SETUP;
        wx_manual(manual);
        unsigned phase=wx_phase(&weather_start,rtc,level && quality && weather.city.enabled &&
            !show_image && page_mode==PC_CLOCK && status!=PC_SETUP && !key_changed &&
            command.field!=PC_MODE && command.field!=PC_WEATHER && revision==view.revision);
        /* Pinned weather is static. Redraw only for a changed value or cache marker. */
        unsigned next_frame=manual ? 21u : phase;
        int weather_changed=next_frame!=weather_frame || (manual &&
            (last_quality!=quality || last_weather.degrees!=weather.data.degrees ||
             last_weather.code!=weather.data.code || last_weather.day!=weather.data.day));
        weather_frame=next_frame;
        last_quality=quality;
        last_weather=weather.data;
        /* Keep one frequency vote across consecutive animation frames only. */
        int playing=phase || (level && show_image && view.animated && !view.paused);
        pc_led_report(rtc);
        unsigned date=date_mode ? pc_month_day(sample,rtc) : 0;
        int tick=date_mode ? date!=last_date :
                 options.blink ? now!=previous : now/60u!=previous/60u;
        int sent=0;
        if (retry || weather_changed || level!=panel.brightness || (level && (image_changed || key_changed ||
            (!weather_frame && !show_image && tick) || status!=old_status))) {
            panel.brightness=level;
            if (manual && !quality) wx_placeholder(&panel);
            else if (weather_frame) wx_draw(&panel,&weather.data,manual?0:phase-1,quality);
            else if (!show_image) pc_render(now,status,date);
            int rc=pc_vote(voted);
            if (!rc) rc=pc_present(mode,show_image ? &view.image : NULL);
            if (rc || !playing) {
                int release=pc_release(voted);
                if (release) return release;
            }
            if (rc==-25) return rc;
            if (rc) {
                /* Recalibrate before the next display attempt. */
                BK_LOGW(PC_TAG,"CLOCK5.2 display retry rc=%d\r\n",rc);
                retry=1;
                mode->shift=NULL;
                rtos_delay_milliseconds(1000);
                continue;
            }
            if (now!=PC_UNSYNCED && previous/60u!=now/60u) {
                BK_LOGI(PC_TAG,"CLOCK5.2 %02u:%02u retries=%u\r\n",
                        now/3600u,(now/60u)%60u,retries);
            }
            sent=1;
            retry=0;
            previous=now;
            last_date=date;
            old_status=status;
        }
        pc_report_ui(&view,sent);
        if (!playing && *voted) {
            int release=pc_release(voted);
            if (release) return release;
        }
        rtos_delay_milliseconds(20);
    }
}

#ifndef PC_TEST
/* Check all five entry points before the first indirect calibration call.
 * The BK7258 AP linker script supplies the bounds. Strip the Thumb bit. */
static int pc_check_iram(void)
{
    extern unsigned char __iram_start__[], __iram_end__[];
    const uintptr_t start=(uintptr_t)__iram_start__, end=(uintptr_t)__iram_end__;
    const uintptr_t entries[]={(uintptr_t)pc_fast,(uintptr_t)pc_pad4,
        (uintptr_t)pc_pad8,(uintptr_t)pc_spin,(uintptr_t)pc_stream};
    for (unsigned i=0;i<sizeof(entries)/sizeof(entries[0]);i++) {
        uintptr_t address=entries[i] & ~(uintptr_t)1;
        if (address<start || address>=end) {
            BK_LOGE(PC_TAG,"CLOCK" PC_VERSION " IRAM mismatch entry=%u addr=0x%x range=0x%x..0x%x\r\n",
                    i,(unsigned)address,(unsigned)start,(unsigned)end);
            return -26;
        }
    }
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " IRAM OK fast=0x%x\r\n",(unsigned)entries[0]);
    return 0;
}
#endif

static void pc_worker(void *arg)
{
    (void)arg;
    BK_LOGI(PC_TAG,"CLOCK" PC_VERSION " START P25 continuous 32x8 GRB limit=%u budget=%u canvas_max=%u\r\n",
            MATRIX_MAX_LEVEL,MATRIX_BUDGET,PC_CANVAS_MAX_SUM);
    pc_timing mode={0};
    int voted=0;
    int rc=pc_init();
#ifndef PC_TEST
    if (!rc) rc=pc_check_iram();
#endif
    if (!rc) {
        rtos_delay_milliseconds(500);
        rc=pc_display(&mode,&voted);
    }
    if (pc_bad_stage) {
        BK_LOGE(PC_TAG,"CLOCK5.2 GPIO mismatch stage=%s cfg=0x%x initial=0x%x\r\n",
                pc_bad_stage,(unsigned)pc_bad_reg,(unsigned)pc_low);
    }
    pc_release(&voted);
    BK_LOGE(PC_TAG,"CLOCK5.2 STOP code=%d retries=%u\r\n",rc,retries);
    rtos_delete_thread(NULL);
}

int main(void)
{
    bk_init();
    pc_load_options();
    pc_load_plan();
    pc_load_art();
    int rc=wx_start();
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"weather thread failed %d\r\n",rc); }
    rc=pc_canvas_start();
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"CLOCK6 canvas thread failed %d\r\n",rc); }
    rc=pc_network_start();
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"CLOCK5.2 network thread failed %d\r\n",rc); }
    rc=rtos_core0_create_thread(&pc_task,7,"matrix",pc_worker,4096,0);
    if (rc!=BK_OK) { BK_LOGE(PC_TAG,"CLOCK5.2 thread failed %d\r\n",rc);return 1; }
    return 0;
}
