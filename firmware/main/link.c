/*
 * Data link to the host under test: the modem UART, and a PPP server that
 * starts when the host dials. lwIP NAPT sends the host traffic to WiFi.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_netif_ppp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "netif/ppp/pppapi.h"
#include "sdkconfig.h"

#include "msim.h"

#define UART_PORT ((uart_port_t)CONFIG_MSIM_UART_NUM)
#define MAX_DELAYED 48

static const char *TAG = "link";

static esp_netif_t *s_ppp;
static struct netif *s_ppp_lwip;
static volatile bool s_ppp_active;
static volatile int s_ppp_port; /* port that carries the PPP session */
static uint32_t s_sessions;

/* Impairments. Loss and latency apply to packets that go to the host.
 * The rate limits apply to the two directions. 0 = no limit. */
static volatile uint32_t s_loss_pct;
static volatile uint32_t s_latency_ms;
static volatile uint32_t s_rate_down_kbps;
static volatile uint32_t s_rate_up_kbps;
static int64_t s_down_free_us; /* time when the downlink is free again */
static int64_t s_up_free_us;
static const char *s_speed = "unlimited";
static netif_output_fn s_orig_output;
static int s_delayed;
static uint32_t s_dropped;

/* ------------------------------------------------------------ impairments */

static void delayed_send(void *arg)
{
    struct pbuf *p = arg;
    s_delayed--;
    s_orig_output(s_ppp_lwip, p, NULL);
    pbuf_free(p);
}

/* Runs in the lwIP thread. */
static err_t impaired_output(struct netif *nif, struct pbuf *p, const ip4_addr_t *addr)
{
    uint32_t loss = s_loss_pct;
    uint32_t latency = s_latency_ms;
    if (loss > 0 && (esp_random() % 100) < loss) {
        s_dropped++;
        return ERR_OK;
    }
    uint32_t rate = s_rate_down_kbps;
    if (rate > 0) {
        /* Shape the traffic: each packet occupies the link for its bit time. */
        int64_t now = esp_timer_get_time();
        if (s_down_free_us < now) {
            s_down_free_us = now;
        }
        int64_t wait_ms = (s_down_free_us - now) / 1000;
        if (wait_ms > 1000) {
            s_dropped++; /* the queue of the simulated network is full */
            return ERR_OK;
        }
        s_down_free_us += (int64_t)p->tot_len * 8000 / rate;
        latency += (uint32_t)wait_ms;
    }
    if (latency == 0) {
        return s_orig_output(nif, p, addr);
    }
    if (s_delayed >= MAX_DELAYED) {
        s_dropped++; /* the delay queue is full, as in a real network */
        return ERR_OK;
    }
    struct pbuf *copy = pbuf_clone(PBUF_RAW, PBUF_RAM, p);
    if (copy == NULL) {
        s_dropped++;
        return ERR_OK;
    }
    s_delayed++;
    sys_timeout(latency, delayed_send, copy);
    return ERR_OK;
}

static esp_err_t install_impairments(void *ctx)
{
    s_orig_output = s_ppp_lwip->output;
    s_ppp_lwip->output = impaired_output;
    return ESP_OK;
}

/* -------------------------------------------------------------------- PPP */

static esp_err_t ppp_transmit(void *handle, void *buffer, size_t len)
{
    if (s_ppp_active) {
        link_write(s_ppp_port, buffer, len);
    }
    return ESP_OK;
}

static esp_err_t ppp_close_now(void *ctx)
{
    /* nocarrier = 1: end the session immediately, with no LCP handshake. */
    ppp_close((ppp_pcb *)s_ppp_lwip->state, 1);
    return ESP_OK;
}

void link_ppp_start(int port)
{
    s_ppp_port = port;
    esp_netif_ppp_config_t cfg;
    esp_netif_dns_info_t dns = {0};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");

    esp_netif_ppp_get_params(s_ppp, &cfg);
    cfg.ppp_error_event_enabled = true;
    cfg.ppp_passive = true;
    cfg.ppp_our_ip4_addr.addr = esp_ip4addr_aton("10.64.64.1");
    cfg.ppp_their_ip4_addr.addr = esp_ip4addr_aton(g_modem.cfg.ip);
    if (sta != NULL && esp_netif_get_dns_info(sta, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK &&
        dns.ip.u_addr.ip4.addr != 0) {
        cfg.ppp_dns1_addr = dns.ip.u_addr.ip4;
    } else {
        cfg.ppp_dns1_addr.addr = esp_ip4addr_aton("8.8.8.8");
    }
    esp_netif_ppp_set_params(s_ppp, &cfg);

    s_ppp_active = true;
    s_sessions++;
    esp_netif_action_start(s_ppp, NULL, 0, NULL);
    ESP_LOGI(TAG, "PPP session %u started on port %d", (unsigned)s_sessions, port);
}

void link_ppp_stop(void)
{
    if (!s_ppp_active) {
        return;
    }
    s_ppp_active = false;
    esp_netif_tcpip_exec(ppp_close_now, NULL);
    esp_netif_action_stop(s_ppp, NULL, 0, NULL);
    ESP_LOGI(TAG, "PPP session stopped by the modem");
}

bool link_ppp_active(void)
{
    return s_ppp_active;
}

/* The host ended the session, or the session failed. */
static void ppp_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_PPP_GOT_IP) {
        esp_netif_napt_enable(s_ppp);
        ESP_LOGI(TAG, "PPP is up, host address %s", g_modem.cfg.ip);
        return;
    }
    if (base == NETIF_PPP_STATUS && (id == NETIF_PPP_ERRORNONE || id >= NETIF_PP_PHASE_OFFSET)) {
        return;
    }
    msim_lock();
    if (s_ppp_active) {
        s_ppp_active = false;
        esp_netif_action_stop(s_ppp, NULL, 0, NULL);
        ms_data_closed(&g_modem, msim_now());
        ESP_LOGI(TAG, "PPP session ended (event %d)", (int)id);
    }
    msim_unlock();
}

/* ------------------------------------------------------------------- UART */

void link_write(int port, const uint8_t *data, size_t len)
{
    if (port == PORT_UART) {
        uart_write_bytes(UART_PORT, data, len);
    } else {
        usb_write(port, data, len);
    }
}

void link_rx(int port, const uint8_t *data, size_t len)
{
    msim_lock();
    uint32_t now = msim_now();
    bool to_ppp = false;
    if (ms_in_data_mode(&g_modem, port)) {
        to_ppp = !ms_data_rx(&g_modem, port, data, len, now) && s_ppp_active;
    } else {
        ms_rx(&g_modem, port, data, len, now);
    }
    msim_unlock();
    if (!to_ppp) {
        return;
    }
    esp_netif_receive(s_ppp, (void *)data, len, NULL);
    uint32_t rate = s_rate_up_kbps;
    if (rate > 0) {
        int64_t t = esp_timer_get_time();
        if (s_up_free_us < t) {
            s_up_free_us = t;
        }
        s_up_free_us += (int64_t)len * 8000 / rate;
        if (port != PORT_UART) {
            /* USB: do not accept more data until the limit permits it. The
             * host sees a busy endpoint. One wait is 50 ms at most. */
            int64_t wait_ms = (s_up_free_us - t) / 1000;
            if (wait_ms > 0) {
                vTaskDelay(pdMS_TO_TICKS(wait_ms > 50 ? 50 : wait_ms));
            }
        }
    }
}

void link_set_baud(uint32_t baud)
{
    uart_wait_tx_done(UART_PORT, pdMS_TO_TICKS(500));
    uart_set_baudrate(UART_PORT, baud);
    ESP_LOGI(TAG, "UART bit rate: %u", (unsigned)baud);
}

void link_poll(uint32_t timeout_ms)
{
    static uint8_t buf[1024];
    size_t max = sizeof(buf);
    uint32_t rate = s_rate_up_kbps;
    if (rate > 0 && s_ppp_active && s_ppp_port == PORT_UART) {
        /* Uplink limit: read from the UART only as fast as the limit permits.
         * With RTS/CTS the host stops. With no flow control the UART buffer
         * becomes full and bytes are lost, which the host sees as packet loss. */
        int64_t wait_us = s_up_free_us - esp_timer_get_time();
        if (wait_us > 0) {
            int64_t max_us = (int64_t)timeout_ms * 1000;
            vTaskDelay(pdMS_TO_TICKS((wait_us < max_us ? wait_us : max_us) / 1000) + 1);
            return;
        }
        max = rate * 1000 / 8 / 50; /* bytes in 20 ms */
        max = max < 64 ? 64 : (max > sizeof(buf) ? sizeof(buf) : max);
    }
    int n = uart_read_bytes(UART_PORT, buf, max, pdMS_TO_TICKS(timeout_ms));
    if (n <= 0) {
        return;
    }
    link_rx(PORT_UART, buf, (size_t)n);
}

esp_err_t link_init(void)
{
    const uart_config_t uart_cfg = {
        .baud_rate = CONFIG_MSIM_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = (CONFIG_MSIM_UART_RTS_GPIO >= 0 && CONFIG_MSIM_UART_CTS_GPIO >= 0)
                         ? UART_HW_FLOWCTRL_CTS_RTS
                         : UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 100,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_driver_install(UART_PORT, 4096, 4096, 0, NULL, 0), TAG, "uart");
    ESP_RETURN_ON_ERROR(uart_param_config(UART_PORT, &uart_cfg), TAG, "uart");
    ESP_RETURN_ON_ERROR(uart_set_pin(UART_PORT, CONFIG_MSIM_UART_TX_GPIO, CONFIG_MSIM_UART_RX_GPIO,
                                     CONFIG_MSIM_UART_RTS_GPIO, CONFIG_MSIM_UART_CTS_GPIO),
                        TAG, "uart");
#if CONFIG_MSIM_SLOT_PULLUPS_EXTERNAL
    /* uart_set_pin() turns on the CTS pull-up. It would feed a host that is off. */
    if (CONFIG_MSIM_UART_CTS_GPIO >= 0) {
        gpio_pullup_dis(CONFIG_MSIM_UART_CTS_GPIO);
    }
#endif

    esp_netif_inherent_config_t base = ESP_NETIF_INHERENT_DEFAULT_PPP();
    const esp_netif_driver_ifconfig_t driver = {
        .handle = (void *)1,
        .transmit = ppp_transmit,
    };
    const esp_netif_config_t netif_cfg = {
        .base = &base,
        .driver = &driver,
        .stack = ESP_NETIF_NETSTACK_DEFAULT_PPP,
    };
    s_ppp = esp_netif_new(&netif_cfg);
    if (s_ppp == NULL) {
        return ESP_FAIL;
    }
    s_ppp_lwip = esp_netif_get_netif_impl(s_ppp);
    esp_netif_tcpip_exec(install_impairments, NULL);

    ESP_RETURN_ON_ERROR(
        esp_event_handler_register(NETIF_PPP_STATUS, ESP_EVENT_ANY_ID, ppp_event, NULL), TAG, "ev");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_GOT_IP, ppp_event, NULL),
                        TAG, "ev");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_PPP_LOST_IP, ppp_event, NULL),
                        TAG, "ev");
    return ESP_OK;
}

/* ---------------------------------------------------------------- control */

static const struct {
    const char *name;
    uint32_t down_kbps;
    uint32_t up_kbps;
} speeds[] = {
    {"unlimited", 0, 0},
    {"nbiot", 26, 62},     /* LTE Cat-NB1 */
    {"catm1", 300, 375},   /* LTE Cat-M1, half duplex */
    {"cat1", 10000, 5000}, /* LTE Cat-1 */
};

bool link_set(const char *key, const char *value)
{
    if (strcmp(key, "speed") == 0) {
        for (size_t i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
            if (strcmp(value, speeds[i].name) == 0) {
                s_rate_down_kbps = speeds[i].down_kbps;
                s_rate_up_kbps = speeds[i].up_kbps;
                s_speed = speeds[i].name;
                return true;
            }
        }
        return false;
    }
    char *end;
    unsigned long v = strtoul(value, &end, 10);
    if (*value == '\0' || *end != '\0') {
        return false;
    }
    if (strcmp(key, "loss_pct") == 0 && v <= 100) {
        s_loss_pct = v;
    } else if (strcmp(key, "latency_ms") == 0 && v <= 10000) {
        s_latency_ms = v;
    } else if (strcmp(key, "rate_down_kbps") == 0 && v <= 100000) {
        s_rate_down_kbps = v;
        s_speed = "custom";
    } else if (strcmp(key, "rate_up_kbps") == 0 && v <= 100000) {
        s_rate_up_kbps = v;
        s_speed = "custom";
    } else {
        return false;
    }
    return true;
}

int link_status_json(char *buf, size_t size)
{
    return snprintf(buf, size,
                    "{\"ppp\":%s,\"ppp_port\":%d,\"sessions\":%u,\"speed\":\"%s\",\"rate_down_kbps\":%u,"
                    "\"rate_up_kbps\":%u,\"loss_pct\":%u,\"latency_ms\":%u,\"dropped\":%u}",
                    s_ppp_active ? "true" : "false", s_ppp_active ? s_ppp_port : -1,
                    (unsigned)s_sessions, s_speed,
                    (unsigned)s_rate_down_kbps, (unsigned)s_rate_up_kbps, (unsigned)s_loss_pct,
                    (unsigned)s_latency_ms, (unsigned)s_dropped);
}
