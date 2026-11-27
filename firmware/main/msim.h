/* Shared declarations of the firmware modules. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "modemsim.h"

/* The one simulated modem. Hold the lock for each call into the core. */
extern ms_modem_t g_modem;
void msim_lock(void);
void msim_unlock(void);
uint32_t msim_now(void);

/* AT ports of the core */
#define PORT_UART 0
#define PORT_USB_AT 1
#define PORT_USB_MODEM 2

/* link.c - UART and PPP */
esp_err_t link_init(void);
/* Read from the UART and give the bytes to the core or to PPP. Blocks for a
 * maximum of timeout_ms. Call with the lock released. */
void link_poll(uint32_t timeout_ms);
void link_write(int port, const uint8_t *data, size_t len);
/* Bytes from the host on a port. Call with the lock released. */
void link_rx(int port, const uint8_t *data, size_t len);
void link_set_baud(uint32_t baud);
void link_ppp_start(int port);
void link_ppp_stop(void);
bool link_ppp_active(void);
bool link_set(const char *key, const char *value);
int link_status_json(char *buf, size_t size);

/* usb.c - USB composite device (Quectel layout) */
esp_err_t usb_init(void);
/* Connect or disconnect the device, as a modem does at power on and off. */
void usb_set_connected(bool connected);
/* Use the USB identity of this profile. The device enumerates again. */
void usb_set_profile(const ms_profile_t *profile);
void usb_write(int port, const uint8_t *data, size_t len);
/* Send text on the NMEA interface. The text is lost if the host does not read. */
void usb_nmea_write(const char *data, size_t len);
int usb_status_json(char *buf, size_t size);

/* gnss.c - position source (gpsd client) and NMEA output */
void gnss_start(void);
/* Send the NMEA sentences one time each second. Call with the lock released. */
void gnss_poll(void);
bool gnss_set(const char *key, const char *value);
int gnss_status_json(char *buf, size_t size);

/* board.c - slot signals */
void board_init(void);
/* Read the inputs and drive the outputs. Call with the lock held. */
void board_poll(uint32_t now);
void board_ring(uint32_t now);
int board_status_json(char *buf, size_t size);

/* control.c - HTTP API */
esp_err_t control_start(void);
