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

/* link.c - UART and PPP */
esp_err_t link_init(void);
/* Read from the UART and give the bytes to the core or to PPP. Blocks for a
 * maximum of timeout_ms. Call with the lock released. */
void link_poll(uint32_t timeout_ms);
void link_write(const uint8_t *data, size_t len);
void link_set_baud(uint32_t baud);
void link_ppp_start(void);
void link_ppp_stop(void);
bool link_ppp_active(void);
bool link_set(const char *key, const char *value);
int link_status_json(char *buf, size_t size);

/* board.c - slot signals */
void board_init(void);
/* Read the inputs and drive the outputs. Call with the lock held. */
void board_poll(uint32_t now);
void board_ring(uint32_t now);
int board_status_json(char *buf, size_t size);

/* control.c - HTTP API */
esp_err_t control_start(void);
