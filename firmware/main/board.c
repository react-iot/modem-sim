/* Slot signals: power/reset, W_DISABLE#, DTR, RI, LED_WWAN#. */
#include <stdio.h>

#include "driver/gpio.h"
#include "sdkconfig.h"

#include "msim.h"

#define RI_PULSE_MS 120

#if CONFIG_MSIM_SLOT_PULLUPS_EXTERNAL
#define SLOT_PULLUP GPIO_PULLUP_DISABLE
#else
#define SLOT_PULLUP GPIO_PULLUP_ENABLE
#endif

static bool s_power = true;
static bool s_ri_active;
static uint32_t s_ri_deadline;

static void input_init(int pin)
{
    if (pin >= 0) {
        gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << pin,
            .mode = GPIO_MODE_INPUT,
            /* Open input = signal not active. The cards have external pull-ups to
             * the host 3.3 V instead, so that a host that is off is not fed. */
            .pull_up_en = SLOT_PULLUP,
        };
        gpio_config(&cfg);
    }
}

static void output_init(int pin, gpio_mode_t mode)
{
    if (pin >= 0) {
        gpio_config_t cfg = {.pin_bit_mask = 1ULL << pin, .mode = mode};
        gpio_set_level(pin, 1);
        gpio_config(&cfg);
        gpio_set_level(pin, 1);
    }
}

/* Level of an input. A pin that is not used reads as high (not active). */
static bool high(int pin)
{
    return pin < 0 || gpio_get_level(pin) != 0;
}

void board_init(void)
{
    input_init(CONFIG_MSIM_POWER_N_GPIO);
    input_init(CONFIG_MSIM_RESET_N_GPIO);
    input_init(CONFIG_MSIM_W_DISABLE_N_GPIO);
    input_init(CONFIG_MSIM_DTR_N_GPIO);
    output_init(CONFIG_MSIM_RI_N_GPIO, GPIO_MODE_OUTPUT);
    output_init(CONFIG_MSIM_LED_WWAN_N_GPIO, GPIO_MODE_OUTPUT_OD);
}

void board_ring(uint32_t now)
{
    if (CONFIG_MSIM_RI_N_GPIO >= 0) {
        gpio_set_level(CONFIG_MSIM_RI_N_GPIO, 0);
        s_ri_active = true;
        s_ri_deadline = now + RI_PULSE_MS;
    }
}

void board_poll(uint32_t now)
{
    bool power = high(CONFIG_MSIM_POWER_N_GPIO) && high(CONFIG_MSIM_RESET_N_GPIO);
    if (power != s_power) {
        s_power = power;
        if (power) {
            ms_reset(&g_modem, now);
        } else {
            ms_power_off(&g_modem);
        }
    }
    ms_set_rf_kill(&g_modem, !high(CONFIG_MSIM_W_DISABLE_N_GPIO), now);
    if (CONFIG_MSIM_DTR_N_GPIO >= 0) {
        ms_set_dtr(&g_modem, !high(CONFIG_MSIM_DTR_N_GPIO), now);
    }
    if (s_ri_active && (int32_t)(now - s_ri_deadline) >= 0) {
        s_ri_active = false;
        gpio_set_level(CONFIG_MSIM_RI_N_GPIO, 1);
    }
    if (CONFIG_MSIM_LED_WWAN_N_GPIO >= 0) {
        gpio_set_level(CONFIG_MSIM_LED_WWAN_N_GPIO, ms_is_registered(&g_modem) ? 0 : 1);
    }
}

int board_status_json(char *buf, size_t size)
{
    return snprintf(buf, size, "{\"power_n\":%d,\"reset_n\":%d,\"w_disable_n\":%d,\"dtr_n\":%d}",
                    high(CONFIG_MSIM_POWER_N_GPIO), high(CONFIG_MSIM_RESET_N_GPIO),
                    high(CONFIG_MSIM_W_DISABLE_N_GPIO),
                    high(CONFIG_MSIM_DTR_N_GPIO));
}
