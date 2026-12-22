#pragma once
#include "art.h"

#include "weather.h"

#define PC_VERSION "8.3.2"
enum pc_field {
    PC_NONE, PC_FONT, PC_TINT, PC_LEVEL, PC_H12, PC_BLINK, PC_POWER,
    PC_MODE, PC_PAUSE, PC_NEXT, PC_SCHEDULE,
    PC_STORE, PC_ERASE, PC_BOOT, PC_INTRO, PC_WEATHER
};
enum pc_mode { PC_CLOCK, PC_DATE, PC_STILL, PC_MOTION, PC_WEATHER_MODE };
/* Six byte EasyFlash record, independent of the style preferences. */
typedef struct { uint8_t version,enabled,off_h,off_m,wake_h,wake_m; } pc_schedule;
typedef struct {
    enum pc_field field;
    unsigned value,effect;
    pc_schedule plan;
    const char *pixels;
} pc_command;

static inline unsigned pc_off_minute(pc_schedule p) { return p.off_h*60u+p.off_m; }
static inline unsigned pc_wake_minute(pc_schedule p) { return p.wake_h*60u+p.wake_m; }

static inline int pc_valid_plan(pc_schedule p)
{
    return p.version==1 && p.enabled<=1 && p.off_h<24 && p.wake_h<24 &&
           p.off_m<60 && p.wake_m<60 && pc_off_minute(p)!=pc_wake_minute(p);
}

static inline uint8_t pc_pair(const char *p)
{
    return (uint8_t)((p[0]-'0')*10+(p[1]-'0'));
}

typedef struct {
    unsigned timer,off,wake,boot,effect,intro,filled,weather;
    unsigned font,tint,level,h12,blink,power,mode,preset,paused,save;
} pc_state;

/* One change per message. This keeps a stale browser from overwriting
 * unrelated key presses. Accept only exact, bounded wire values. */
static inline pc_command pc_parse_command(const char *body)
{
    static const struct {
        const char *prefix;
        enum pc_field field;
        unsigned max;
    } fields[]={
        {"font=",PC_FONT,1},{"tint=",PC_TINT,6},{"level=",PC_LEVEL,3},
        {"h12=",PC_H12,1},{"blink=",PC_BLINK,1},{"power=",PC_POWER,1},
        {"pause=",PC_PAUSE,1},{"next=",PC_NEXT,0}
    };
    static const char *const modes[]={"mode=clock","mode=date","mode=still","mode=motion","mode=weather"};
    if (!strncmp(body,"weather=",8)) {
        wx_city check;
        if (!wx_parse_city(body+8,&check)) return (pc_command){0};
        return (pc_command){.field=PC_WEATHER,.pixels=body+8};
    }
    /* One update for both selectors. V8.2 pages send just the ID. */
    if (!strncmp(body,"boot=",5) || !strncmp(body,"intro=",6)) {
        enum pc_field field=*body=='b' ? PC_BOOT : PC_INTRO;
        const char *v=body+(field==PC_BOOT ? 5 : 6);
        if (v[0]<'0' || v[0]>'0'+(int)PC_INTRO_MAX) return (pc_command){0};
        unsigned id=(unsigned)(v[0]-'0'),effect=pc_default_effect(id);
        if (v[1]) {
            if (strncmp(v+1,"&effect=",8) || v[9]<'0' ||
                v[9]>='0'+PC_EFFECT_COUNT || v[10]) return (pc_command){0};
            effect=(unsigned)(v[9]-'0');
        }
        return (pc_command){.field=field,.value=id,.effect=effect};
    }
    /* Slots use one-based wire IDs. Only store includes a full drawing. */
    if (!strncmp(body,"store=",6) || !strncmp(body,"erase=",6)) {
        if (body[6]<'1' || body[6]>'0'+(int)PC_ART_SLOTS) return (pc_command){0};
        unsigned slot=(unsigned)(body[6]-'1');
        if (*body=='e') return body[7] ? (pc_command){0} :
            (pc_command){.field=PC_ERASE,.value=slot};
        pc_art check;
        if (strlen(body+7)!=MATRIX_COUNT || !pc_pack_art(&check,body+7)) return (pc_command){0};
        return (pc_command){.field=PC_STORE,.value=slot,.pixels=body+7};
    }
    /* schedule=EHHMMHHMM, atomic enable + off + wake in local time. */
    if (!strncmp(body,"schedule=",9)) {
        const char *p=body+9;
        if (strlen(p)!=9) return (pc_command){0};
        for (unsigned i=0;i<9;i++)
            if (p[i]<'0' || p[i]>'9') return (pc_command){0};
        pc_schedule plan={1,(uint8_t)(p[0]-'0'),pc_pair(p+1),pc_pair(p+3),
                          pc_pair(p+5),pc_pair(p+7)};
        if (!pc_valid_plan(plan)) return (pc_command){0};
        return (pc_command){.field=PC_SCHEDULE,.plan=plan};
    }
    for (unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++)
        if (!strcmp(body,modes[i])) return (pc_command){.field=PC_MODE,.value=i};
    for (unsigned i=0;i<sizeof(fields)/sizeof(*fields);i++) {
        size_t n=strlen(fields[i].prefix);
        if (!strncmp(body,fields[i].prefix,n) && body[n]>='0' &&
            body[n]<='0'+(int)fields[i].max && !body[n+1])
            return (pc_command){.field=fields[i].field,.value=(unsigned)(body[n]-'0')};
    }
    return (pc_command){0};
}

/* The MCU emits GRB in the top three bytes. All channels fit in
 * one hex digit. Send RGB triplets left to right, top to bottom. */
static inline void pc_preview(char *dst,const uint32_t *frame,matrix_layout layout)
{
    static const char digits[]="0123456789abcdef";
    for (unsigned y=0;y<MATRIX_HEIGHT;y++) {
        for (unsigned x=0;x<MATRIX_WIDTH;x++) {
            uint32_t w=frame[matrix_index(layout,x,y)];
            *dst++=digits[(w>>16)&15u];
            *dst++=digits[(w>>24)&15u];
            *dst++=digits[(w>>8)&15u];
        }
    }
    *dst=0;
}

pc_command pc_web_take(void);
void pc_web_report(const pc_state *state,const uint32_t *frame,matrix_layout layout,
                   const pc_art *album);
void pc_canvas_intro(unsigned id,unsigned effect,const pc_art *art);
void pc_cancel_intro(void);
