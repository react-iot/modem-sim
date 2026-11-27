/*
 * USB composite device with the interface layout of the Quectel modems.
 *
 *   Interface 0  DM (diagnostics)   accepts and discards data
 *   Interface 1  NMEA               accepts and discards data
 *   Interface 2  AT                 AT commands (core port 1)
 *   Interface 3  Modem              AT commands and PPP (core port 2)
 *
 * All interfaces are vendor-specific with two bulk endpoints, as on the real
 * modules. With a Quectel vendor and product ID, the Linux "option" driver
 * makes ttyUSB0 to ttyUSB3 and ModemManager finds the AT ports on interfaces
 * 2 and 3.
 *
 * The ESP32-S3 has four IN endpoints for an application. The four serial
 * interfaces use all of them, so a network interface (QMI, ECM) is not possible
 * in this layout.
 */
#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"

#include "msim.h"

#if CONFIG_MSIM_USB

#include "device/usbd_pvt.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tusb.h"

enum { ITF_DM, ITF_NMEA, ITF_AT, ITF_MODEM, ITF_COUNT };

#define EP_SIZE 64
#define CONFIG_LEN (TUD_CONFIG_DESC_LEN + ITF_COUNT * TUD_VENDOR_DESC_LEN)
#define CDC_SET_CONTROL_LINE_STATE 0x22

static const char *TAG = "usb";

static tusb_desc_device_t s_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .bcdDevice = 0x0318,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

static const uint8_t s_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_LEN, 0, 500),
    TUD_VENDOR_DESCRIPTOR(ITF_DM, 0, 0x01, 0x81, EP_SIZE),
    TUD_VENDOR_DESCRIPTOR(ITF_NMEA, 0, 0x02, 0x82, EP_SIZE),
    TUD_VENDOR_DESCRIPTOR(ITF_AT, 0, 0x03, 0x83, EP_SIZE),
    TUD_VENDOR_DESCRIPTOR(ITF_MODEM, 0, 0x04, 0x84, EP_SIZE),
};

static char s_manufacturer[32];
static char s_product[32];
static char s_serial[20];
static const char *s_strings[] = {"\x09\x04", s_manufacturer, s_product, s_serial};

static bool s_installed;
static bool s_connected;
static SemaphoreHandle_t s_write_lock;
static uint32_t s_tx_dropped;

/* USB identity for a module profile. */
static void set_identity(const ms_profile_t *profile)
{
    if (strcmp(profile->name, "ec25") == 0) {
        s_device.idVendor = 0x2C7C;
        s_device.idProduct = 0x0125;
    } else if (strcmp(profile->name, "bg96") == 0) {
        s_device.idVendor = 0x2C7C;
        s_device.idProduct = 0x0296;
    } else {
        /* Not a registered ID. A Linux host needs a manual bind to "option". */
        s_device.idVendor = 0xCAFE;
        s_device.idProduct = 0x4D53;
    }
    snprintf(s_manufacturer, sizeof(s_manufacturer), "%s", profile->manufacturer);
    snprintf(s_product, sizeof(s_product), "%s", profile->model);
}

/* ------------------------------------------- driver for DM and NMEA */

static uint8_t s_sink_ep[2];
static uint8_t s_sink_buf[2][EP_SIZE];
static uint8_t s_nmea_ep; /* IN endpoint of the NMEA interface */
static uint8_t s_nmea_buf[256];

static void sink_init(void)
{
}

static bool sink_deinit(void)
{
    return true;
}

static void sink_reset(uint8_t rhport)
{
    s_sink_ep[0] = s_sink_ep[1] = 0;
    s_nmea_ep = 0;
}

static uint16_t sink_open(uint8_t rhport, const tusb_desc_interface_t *itf, uint16_t max_len)
{
    if (itf->bInterfaceNumber > ITF_NMEA) {
        return 0; /* the TinyUSB vendor class has the AT and modem interfaces */
    }
    uint16_t len = (uint16_t)(sizeof(tusb_desc_interface_t) +
                              itf->bNumEndpoints * sizeof(tusb_desc_endpoint_t));
    TU_VERIFY(max_len >= len, 0);
    const uint8_t *desc = tu_desc_next(itf);
    for (uint8_t i = 0; i < itf->bNumEndpoints; i++) {
        const tusb_desc_endpoint_t *ep = (const tusb_desc_endpoint_t *)desc;
        TU_ASSERT(usbd_edpt_open(rhport, ep), 0);
        if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_OUT) {
            /* Accept the data from the host. Nothing reads it. */
            s_sink_ep[itf->bInterfaceNumber] = ep->bEndpointAddress;
            usbd_edpt_xfer(rhport, ep->bEndpointAddress, s_sink_buf[itf->bInterfaceNumber], EP_SIZE,
                           false);
        } else if (itf->bInterfaceNumber == ITF_NMEA) {
            s_nmea_ep = ep->bEndpointAddress;
        }
        desc = tu_desc_next(desc);
    }
    return len;
}

static bool line_state_request(uint8_t rhport, uint8_t stage, const tusb_control_request_t *req)
{
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
        req->bRequest == CDC_SET_CONTROL_LINE_STATE) {
        return tud_control_status(rhport, req);
    }
    return false;
}

static bool sink_xfer(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t bytes)
{
    for (int i = 0; i < 2; i++) {
        if (ep_addr == s_sink_ep[i] && s_sink_ep[i] != 0) {
            usbd_edpt_xfer(rhport, ep_addr, s_sink_buf[i], EP_SIZE, false);
        }
    }
    return true;
}

static const usbd_class_driver_t s_sink_driver = {
    .name = "MSIM_SINK",
    .init = sink_init,
    .deinit = sink_deinit,
    .reset = sink_reset,
    .open = sink_open,
    .control_xfer_cb = line_state_request,
    .xfer_cb = sink_xfer,
};

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &s_sink_driver;
}

/* ----------------------------------------------- AT and modem ports */

static int port_of_vendor(uint8_t idx)
{
    return idx == 0 ? PORT_USB_AT : PORT_USB_MODEM;
}

/* TinyUSB task: data from the host is in the receive buffer. */
void tud_vendor_rx_cb(uint8_t idx, const uint8_t *buffer, uint16_t bufsize)
{
    uint8_t buf[256];
    uint32_t n;
    while ((n = tud_vendor_n_read(idx, buf, sizeof(buf))) > 0) {
        link_rx(port_of_vendor(idx), buf, n);
    }
}

/* The Linux driver sends SET_CONTROL_LINE_STATE to each interface. DTR off on
 * the port that has the data session ends the session, as with a DTR pin. */
bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, const tusb_control_request_t *req)
{
    if (stage == CONTROL_STAGE_SETUP && req->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
        req->bRequest == CDC_SET_CONTROL_LINE_STATE && (req->wValue & 1) == 0) {
        uint8_t itf = tu_u16_low(req->wIndex);
        if (itf == ITF_AT || itf == ITF_MODEM) {
            msim_lock();
            ms_hangup(&g_modem, itf == ITF_AT ? PORT_USB_AT : PORT_USB_MODEM, msim_now());
            msim_unlock();
        }
    }
    return line_state_request(rhport, stage, req);
}

void usb_write(int port, const uint8_t *data, size_t len)
{
    uint8_t idx = port == PORT_USB_AT ? 0 : 1;
    if (!s_installed || !tud_mounted()) {
        return; /* no host: the bytes are lost, as with an open serial line */
    }
    xSemaphoreTake(s_write_lock, portMAX_DELAY);
    int waits = 0;
    while (len > 0) {
        uint32_t n = tud_vendor_n_write(idx, data, len);
        data += n;
        len -= n;
        tud_vendor_n_write_flush(idx);
        if (len > 0) {
            /* The buffer is full. Wait for the host to read, 200 ms at most. */
            if (++waits > 20 || !tud_mounted()) {
                s_tx_dropped += len;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    xSemaphoreGive(s_write_lock);
}

void usb_nmea_write(const char *data, size_t len)
{
    uint8_t ep = s_nmea_ep;
    if (!s_installed || !tud_mounted() || ep == 0 || len == 0) {
        return;
    }
    /* If the last block is not sent (the host does not read the port), this
     * block is lost. Old positions have no value. */
    if (!usbd_edpt_claim(0, ep)) {
        return;
    }
    if (len > sizeof(s_nmea_buf)) {
        len = sizeof(s_nmea_buf);
    }
    memcpy(s_nmea_buf, data, len);
    usbd_edpt_xfer(0, ep, s_nmea_buf, (uint16_t)len, false);
}

/* -------------------------------------------------------- lifecycle */

void usb_set_connected(bool connected)
{
    if (!s_installed || connected == s_connected) {
        return;
    }
    s_connected = connected;
    if (connected) {
        tud_connect();
    } else {
        tud_disconnect();
    }
    ESP_LOGI(TAG, "USB device %s", connected ? "connected" : "disconnected");
}

void usb_set_profile(const ms_profile_t *profile)
{
    /* A new profile restarts the modem, so the device is not on the bus now
     * or goes off the bus in the same loop of the modem task. The host reads
     * the new descriptors when the device connects again. */
    usb_set_connected(false);
    set_identity(profile);
}

esp_err_t usb_init(void)
{
    s_write_lock = xSemaphoreCreateMutex();
    msim_lock();
    set_identity(g_modem.profile);
    snprintf(s_serial, sizeof(s_serial), "%s", g_modem.cfg.imei);
    msim_unlock();

    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG();
    cfg.descriptor.device = &s_device;
    cfg.descriptor.string = s_strings;
    cfg.descriptor.string_count = sizeof(s_strings) / sizeof(s_strings[0]);
    cfg.descriptor.full_speed_config = s_config;
    esp_err_t err = tinyusb_driver_install(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    s_installed = true;
    s_connected = true;
    usb_set_connected(false); /* the modem connects when its boot is complete */
    return ESP_OK;
}

int usb_status_json(char *buf, size_t size)
{
    return snprintf(buf, size,
                    "{\"enabled\":true,\"connected\":%s,\"mounted\":%s,\"vid\":\"%04x\",\"pid\":\"%04x\","
                    "\"tx_dropped\":%u}",
                    s_connected ? "true" : "false", (s_installed && tud_mounted()) ? "true" : "false",
                    s_device.idVendor, s_device.idProduct, (unsigned)s_tx_dropped);
}

#else /* no USB device on this target */

esp_err_t usb_init(void) { return ESP_OK; }
void usb_set_connected(bool connected) { (void)connected; }
void usb_set_profile(const ms_profile_t *profile) { (void)profile; }
void usb_write(int port, const uint8_t *data, size_t len) { (void)port; (void)data; (void)len; }
void usb_nmea_write(const char *data, size_t len) { (void)data; (void)len; }
int usb_status_json(char *buf, size_t size) { return snprintf(buf, size, "{\"enabled\":false}"); }

#endif
