#ifndef PIXEL_CLOCK_APP_H
#define PIXEL_CLOCK_APP_H
#include <stdint.h>
#include "clock_time.h"

enum pc_status { PC_JOINING, PC_WAIT_NTP, PC_SYNCED, PC_SETUP, PC_OFFLINE };
int pc_network_start(void);
uint64_t pc_time_sample(void);
enum pc_status pc_network_status(void);
void pc_request_setup(void);
void pc_cancel_setup(void);
/* 100% retains the V3 channel/frame limits. */
void pc_set_brightness(unsigned percent);
#endif
