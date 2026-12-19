#ifndef PC_PORTAL_H
#define PC_PORTAL_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PC_AP_IP "192.168.4.1"
#define PC_AP_NAME "PixelClock-Setup"
#define PC_WINDOW_US (120ULL * 1000000u)
typedef struct { char ssid[33], password[65]; } pc_wifi;
enum pc_result { PC_ERROR=-1, PC_TIMEOUT, PC_SUBMIT, PC_REUSE, PC_CANCEL };
enum pc_result pc_portal(pc_wifi *pending, int saved);
void pc_setup_ready(void);

static inline int pc_wifi_valid(const pc_wifi *w)
{
    return w->ssid[32]==0 && w->password[63]==0 && w->password[64]==0 &&
           w->ssid[0]!=0 && strlen(w->password)>=8;
}
#endif
