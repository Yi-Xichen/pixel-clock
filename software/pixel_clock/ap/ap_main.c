#include <os/os.h>
#include <components/system.h>
#include "bk_private/bk_init.h"

int main(void)
{
    bk_init();
    BK_LOGI("pixel_clock", "PIXEL_CLOCK READY (BK7258 AP)\r\n");
    return 0;
}
