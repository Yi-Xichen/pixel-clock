/* Standalone meter test. Disconnect the panel before powering the board.
 * pixelbuild stages this file as ap_main.c in a separate project. */
#include <os/os.h>
#include <components/system.h>
#include "bk_private/bk_init.h"
#include <driver/gpio.h>
#include <gpio_driver.h>

#define PROBE_TAG "p25dc"
#define PROBE_PIN GPIO_25
#define PROBE_MS 5000u

static beken_thread_t probe_task;

static int check_call(const char *stage, bk_err_t rc)
{
    if (rc == BK_OK) return 0;
    BK_LOGE(PROBE_TAG, "P25 STATIC STOP %s rc=%d\r\n", stage, (int)rc);
    return 1;
}

static int probe_hold(unsigned high)
{
    const char *level = high ? "HIGH" : "LOW";
    bk_err_t rc = high ? bk_gpio_set_output_high(PROBE_PIN)
                       : bk_gpio_set_output_low(PROBE_PIN);
    if (check_call(level, rc)) return 1;

    /* This reads the output latch only. Measure the pad with a meter. */
    if ((unsigned)bk_gpio_get_output(PROBE_PIN) != high) {
        BK_LOGE(PROBE_TAG, "P25 STATIC STOP latch mismatch %s\r\n", level);
        return 1;
    }
    BK_LOGI(PROBE_TAG, "P25 STATIC %s 5s\r\n", level);
    rtos_delay_milliseconds(PROBE_MS);
    return 0;
}

static void probe_worker(void *arg)
{
    (void)arg;
    BK_LOGI(PROBE_TAG, "P25 STATIC START - panel disconnected only\r\n");
    gpio_config_t cfg = {
        .io_mode = GPIO_OUTPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE,
        .func_mode = GPIO_SECOND_FUNC_DISABLE
    };
    if (check_call("init", bk_gpio_driver_init()) ||
        check_call("unmap", gpio_dev_unmap(PROBE_PIN)) ||
        check_call("config", bk_gpio_set_config(PROBE_PIN, &cfg))) {
        rtos_delete_thread(NULL);
        return;
    }

    while (!probe_hold(0) && !probe_hold(1)) {
        /* Repeat until reset, power-off, or a GPIO error. */
    }
    if (check_call("return low", bk_gpio_set_output_low(PROBE_PIN))) {
        check_call("disable", bk_gpio_disable_output(PROBE_PIN));
    }
    rtos_delete_thread(NULL);
}

int main(void)
{
    bk_init();
    return check_call("thread", rtos_core0_create_thread(
        &probe_task, 7, "p25dc", probe_worker, 4096, 0));
}
