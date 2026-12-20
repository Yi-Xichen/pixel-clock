#pragma once
#include "canvas.h"

#define PC_VERSION "8.0.1"
enum pc_field {
    PC_NONE, PC_FONT, PC_TINT, PC_LEVEL, PC_H12, PC_BLINK, PC_POWER,
    PC_MODE, PC_PAUSE, PC_NEXT
};
enum pc_mode { PC_CLOCK, PC_DATE, PC_STILL, PC_MOTION };
typedef struct { enum pc_field field; unsigned value; } pc_command;
typedef struct {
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
    static const char *const modes[]={"mode=clock","mode=date","mode=still","mode=motion"};
    for (unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++)
        if (!strcmp(body,modes[i])) return (pc_command){PC_MODE,i};
    for (unsigned i=0;i<sizeof(fields)/sizeof(*fields);i++) {
        size_t n=strlen(fields[i].prefix);
        if (!strncmp(body,fields[i].prefix,n) && body[n]>='0' &&
            body[n]<='0'+(int)fields[i].max && !body[n+1])
            return (pc_command){fields[i].field,(unsigned)(body[n]-'0')};
    }
    return (pc_command){PC_NONE,0};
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
void pc_web_report(const pc_state *state,const uint32_t *frame,matrix_layout layout);
