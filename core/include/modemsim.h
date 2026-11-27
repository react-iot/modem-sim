/*
 * modemsim core - a portable simulation of a cellular modem AT interface.
 *
 * The core has no dependency on an operating system or on ESP-IDF. The caller
 * supplies the time (milliseconds, wrap is permitted) and the I/O callbacks.
 * The core is not thread-safe: the caller must serialise all calls.
 */
#ifndef MODEMSIM_H
#define MODEMSIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MS_LINE_MAX 256
#define MS_TX_MAX 1024
#define MS_MAX_PDP 4
#define MS_MAX_PORTS 3 /* AT ports, for example: UART, USB AT, USB modem */

/* State of the simulated SIM. */
typedef enum {
    MS_SIM_READY = 0,
    MS_SIM_ABSENT,
    MS_SIM_PIN,     /* PIN is necessary (AT+CPIN="....") */
    MS_SIM_PUK,
    MS_SIM_FAILURE,
} ms_sim_t;

/* Behaviour of the simulated network. */
typedef enum {
    MS_NET_HOME = 0, /* registration is accepted, home network */
    MS_NET_ROAMING,  /* registration is accepted, roaming */
    MS_NET_DENIED,   /* registration is denied */
    MS_NET_NONE,     /* no coverage: the modem searches and finds nothing */
} ms_net_t;

/* Access technology, 3GPP TS 27.007 <AcT> values. */
typedef enum {
    MS_RAT_GSM = 0,
    MS_RAT_UTRAN = 2,
    MS_RAT_LTE = 7,
    MS_RAT_CATM1 = 8,
    MS_RAT_NBIOT = 9,
} ms_rat_t;

/* 3GPP registration <stat> values. */
enum {
    MS_REG_IDLE = 0,
    MS_REG_HOME = 1,
    MS_REG_SEARCHING = 2,
    MS_REG_DENIED = 3,
    MS_REG_UNKNOWN = 4,
    MS_REG_ROAMING = 5,
};

/* Identity of the simulated module. */
typedef struct {
    const char *name; /* key used to select the profile */
    const char *manufacturer;
    const char *model;
    const char *revision;
    const char *band; /* text for AT+QNWINFO */
    uint32_t channel; /* EARFCN for AT+QNWINFO */
    ms_rat_t rat;
    bool quectel; /* accept the Quectel AT+Q... commands */
} ms_profile_t;

extern const ms_profile_t ms_profile_bg96;
extern const ms_profile_t ms_profile_ec25;
extern const ms_profile_t ms_profile_generic;
const ms_profile_t *ms_profile_find(const char *name);

/* GNSS position. The values are integers so that the core needs no
 * floating-point library. */
typedef struct {
    bool fix;
    int32_t lat_udeg;    /* latitude, 1e-6 degree, north is positive */
    int32_t lon_udeg;    /* longitude, 1e-6 degree, east is positive */
    int32_t alt_dm;      /* altitude above mean sea level, 0.1 m */
    int32_t speed_dkmh;  /* speed over ground, 0.1 km/h */
    int32_t course_ddeg; /* course over ground, 0.1 degree */
    int32_t hdop_d;      /* horizontal dilution of precision, 0.1 */
    int32_t sats;        /* satellites in use */
} ms_gnss_t;

/* Scenario: all values can change while the modem operates. After a change,
 * call ms_apply(). */
typedef struct {
    ms_sim_t sim;
    char pin[9];
    char imei[17];
    char imsi[17];
    char iccid[23];
    char msisdn[17];

    ms_net_t net;
    int rssi_dbm; /* -113 or less = no signal */
    int rsrp_dbm;
    int rsrq_db;
    int sinr_db;
    char oper[24];
    char plmn[8];
    uint16_t tac;
    uint32_t cell_id;
    char ip[16]; /* address that AT+CGPADDR shows */

    ms_gnss_t gnss;
    bool gnss_auto;     /* GNSS is on after a reset (no AT+QGPS=1 necessary) */

    uint32_t baud;      /* UART bit rate after a reset */
    uint32_t boot_ms;   /* time from reset to "RDY" */
    uint32_t search_ms; /* time in "searching" before registration */

    /* Faults */
    uint32_t reply_delay_ms; /* delay before each reply */
    bool mute;               /* the modem gives no output (hang) */
    bool dial_fail;          /* each dial attempt gives NO CARRIER */
    char apn_required[64];   /* if not empty, dial fails with a different APN */
} ms_config_t;

typedef struct {
    /* Bytes for the host on an AT port. Mandatory. */
    void (*write)(void *ctx, int port, const uint8_t *data, size_t len);
    /* The host dialled on this port and CONNECT was sent: start PPP. Optional. */
    void (*data_enter)(void *ctx, int port);
    /* The data session ended on the modem side: stop PPP. Optional. */
    void (*data_exit)(void *ctx, int port);
    /* Change the UART bit rate of port 0 (AT+IPR or a reset). The reply to AT+IPR is
     * already written: wait until it is sent, then change. Optional. */
    void (*set_baud)(void *ctx, uint32_t baud);
    /* An unsolicited result code was sent: pulse RI. Optional. */
    void (*ring)(void *ctx);
    void *ctx;
} ms_io_t;

typedef struct {
    bool defined;
    bool active;
    char type[8];
    char apn[64];
} ms_pdp_t;

/* One AT port. Each port has its own command line and reply buffer. All ports
 * share the modem state. Only one port at a time can be in data mode. */
typedef struct {
    bool open;
    bool echo, verbose, quiet;
    bool data_mode;
    char line[MS_LINE_MAX];
    size_t line_len;
    bool line_overflow;
    uint8_t tx[MS_TX_MAX];
    size_t tx_len;
    bool tx_delayed;
    uint32_t tx_deadline;
    bool pending_data_enter;
} ms_port_t;

typedef struct ms_modem {
    const ms_profile_t *profile;
    ms_io_t io;
    ms_config_t cfg;

    bool powered;
    bool booted;
    uint32_t boot_deadline;

    ms_port_t ports[MS_MAX_PORTS];
    ms_port_t *cur; /* port that the output goes to */
    int data_port;  /* port in data mode, or -1 */
    uint8_t cmee;
    uint8_t creg_mode, cgreg_mode, cereg_mode;
    uint8_t cfun;
    uint8_t dtr_mode; /* AT&D */
    bool dtr;
    bool rf_kill;
    bool cops_dereg;
    bool cgatt_detached;
    bool pin_ok;
    uint8_t pin_tries;

    uint8_t reg;
    bool reg_pending;
    uint8_t reg_pending_goal;
    uint32_t reg_deadline;

    ms_pdp_t pdp[MS_MAX_PDP];
    uint32_t baud;         /* bit rate in use */
    uint32_t pending_baud; /* AT+IPR: change after the reply is sent */

    bool gnss_on;
    uint32_t gnss_utc;    /* UTC as Unix seconds at the time gnss_utc_at */
    uint32_t gnss_utc_at; /* value of "now" when gnss_utc was set */

    uint32_t cmd_count;
    uint32_t dial_count;
    uint32_t reset_count;
    char last_cmd[64];
} ms_modem_t;

/* Initialise and start the boot sequence. Port 0 is open. */
void ms_init(ms_modem_t *m, const ms_profile_t *profile, const ms_io_t *io, uint32_t now);
/* Open one more AT port (1 to MS_MAX_PORTS - 1). */
void ms_port_open(ms_modem_t *m, int port);
/* Change the module identity. The modem restarts. */
void ms_set_profile(ms_modem_t *m, const ms_profile_t *profile, uint32_t now);

/* Reset or power-on (RESET# / PERST# released). */
void ms_reset(ms_modem_t *m, uint32_t now);
/* Remove power (RESET# held, FULL_CARD_POWER_OFF#). */
void ms_power_off(ms_modem_t *m);
/* W_DISABLE# input: true = radio off. */
void ms_set_rf_kill(ms_modem_t *m, bool kill, uint32_t now);
/* DTR input of port 0 from the host. true = asserted. */
void ms_set_dtr(ms_modem_t *m, bool asserted, uint32_t now);

/* Bytes from the host while the port is in command mode. */
void ms_rx(ms_modem_t *m, int port, const uint8_t *data, size_t len, uint32_t now);
/* Call regularly (10 ms to 100 ms). */
void ms_tick(ms_modem_t *m, uint32_t now);
/* Call after a change to m->cfg. */
void ms_apply(ms_modem_t *m, uint32_t now);

bool ms_in_data_mode(const ms_modem_t *m, int port);
/* The port that is in data mode, or -1. */
int ms_data_port(const ms_modem_t *m);
bool ms_is_registered(const ms_modem_t *m);
/* Bytes from the host in data mode. Returns true if the core used the bytes
 * (the "+++" escape sequence, received as one isolated block). If the result
 * is false, give the bytes to PPP. */
bool ms_data_rx(ms_modem_t *m, int port, const uint8_t *data, size_t len, uint32_t now);
/* The host dropped DTR on a port that has no DTR pin (a USB port). If the port
 * is in data mode, the session ends with NO CARRIER and PPP stops. */
void ms_hangup(ms_modem_t *m, int port, uint32_t now);
/* The host ended the data session (PPP terminate). Sends NO CARRIER. */
void ms_data_closed(ms_modem_t *m, uint32_t now);
/* The network ends the data session. Sends NO CARRIER and stops PPP. */
void ms_drop_carrier(ms_modem_t *m, uint32_t now);

/* Set the position and the time (Unix seconds, 0 = keep the time). */
void ms_gnss_set(ms_modem_t *m, const ms_gnss_t *gnss, uint32_t utc, uint32_t now);
/* true if the GNSS receiver is on (AT+QGPS=1 or gnss_auto). */
bool ms_gnss_active(const ms_modem_t *m);
/* Write the NMEA sentences of this moment (GGA and RMC) for the NMEA port.
 * Returns the length, or 0 if the GNSS receiver is off. */
int ms_gnss_nmea(const ms_modem_t *m, char *buf, size_t size, uint32_t now);

/* Text control interface, used by the REST API and by tests.
 * Returns false if the key or the value is not valid. */
bool ms_ctl_set(ms_modem_t *m, const char *key, const char *value, uint32_t now);
/* Write the status as JSON. Returns the length (snprintf semantics). */
int ms_status_json(const ms_modem_t *m, char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* MODEMSIM_H */
