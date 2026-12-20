#pragma once
#include <stdint.h>

typedef enum { PC_KEY_NONE,PC_KEY_TAP,PC_KEY_DOUBLE,PC_KEY_HOLD } pc_gesture;
typedef struct {
    uint64_t pressed_at,released_at;
    unsigned stable,samples,armed,held,pending;
} pc_button;

/* Sample active-low GPIO outside the interrupt-masked LED transfer.
 * Require two matching readings, including release after changing contexts.
 * Only keys with a double-click action defer their first tap. */
static inline pc_gesture pc_gesture_read(pc_button *k,int down,int doubles,uint64_t now)
{
    if (!k->armed) {
        if (down) k->samples=0;
        else if (++k->samples==2) { k->armed=1; k->samples=0; }
        return PC_KEY_NONE;
    }
    int edge=0;
    if ((unsigned)down==k->stable) {
        k->samples=0;
    } else if (++k->samples==2) {
        k->stable=(unsigned)down;
        k->samples=0;
        edge=1;
    }
    if (edge && down) k->pressed_at=now;
    if (k->stable && down && !k->held && now-k->pressed_at>=3000000u) {
        k->held=1;
        k->pending=0;
        return PC_KEY_HOLD;
    }
    if (edge && !down) {
        if (k->held) { k->held=0; return PC_KEY_NONE; }
        if (!doubles) return PC_KEY_TAP;
        if (k->pending) { k->pending=0; return PC_KEY_DOUBLE; }
        k->released_at=now;
        k->pending=1;
    }
    if (k->pending && !k->stable && now-k->released_at>=330000u) {
        k->pending=0;
        return PC_KEY_TAP;
    }
    return PC_KEY_NONE;
}
