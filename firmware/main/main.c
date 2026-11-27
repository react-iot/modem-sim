/* modem-sim firmware: a cellular modem simulation for bench tests. */
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "msim.h"

static const char *TAG = "msim";

ms_modem_t g_modem;
static SemaphoreHandle_t s_lock;

void msim_lock(void) { xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); }
void msim_unlock(void) { xSemaphoreGiveRecursive(s_lock); }
uint32_t msim_now(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void io_write(void *ctx, int port, const uint8_t *data, size_t len) { link_write(port, data, len); }
static void io_data_enter(void *ctx, int port) { link_ppp_start(port); }
static void io_data_exit(void *ctx, int port) { link_ppp_stop(); }
static void io_set_baud(void *ctx, uint32_t baud) { link_set_baud(baud); }
static void io_ring(void *ctx) { board_ring(msim_now()); }

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "WiFi connected. Control page: http://" IPSTR "/", IP2STR(&e->ip_info.ip));
    }
}

static void wifi_start(void)
{
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, CONFIG_MSIM_WIFI_SSID, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, CONFIG_MSIM_WIFI_PASSWORD, sizeof(cfg.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void modem_task(void *arg)
{
    const ms_profile_t *profile = g_modem.profile;
    for (;;) {
        link_poll(20);
        msim_lock();
        uint32_t now = msim_now();
        board_poll(now);
        ms_tick(&g_modem, now);
        bool booted = g_modem.booted;
        const ms_profile_t *current = g_modem.profile;
        msim_unlock();
        /* The USB device is on the bus only while the modem operates. */
        if (current != profile) {
            profile = current;
            usb_set_profile(profile);
        }
        usb_set_connected(booted);
        gnss_poll();
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    s_lock = xSemaphoreCreateRecursiveMutex();
    board_init();
    ESP_ERROR_CHECK(link_init());

    const ms_profile_t *profile = ms_profile_find(CONFIG_MSIM_PROFILE_NAME);
    const ms_io_t io = {
        .write = io_write,
        .data_enter = io_data_enter,
        .data_exit = io_data_exit,
        .set_baud = io_set_baud,
        .ring = io_ring,
    };
    msim_lock();
    ms_init(&g_modem, profile ? profile : &ms_profile_generic, &io, msim_now());
    g_modem.cfg.baud = g_modem.baud = CONFIG_MSIM_UART_BAUD;
    ms_port_open(&g_modem, PORT_USB_AT);
    ms_port_open(&g_modem, PORT_USB_MODEM);
    msim_unlock();

    ESP_ERROR_CHECK(usb_init());
    wifi_start();
    ESP_ERROR_CHECK(control_start());
    gnss_start();
    xTaskCreate(modem_task, "modem", 6144, NULL, 10, NULL);
    ESP_LOGI(TAG, "Modem simulator started, profile %s", g_modem.profile->name);
}
