/* modemsim core - see modemsim.h */
#include "modemsim.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- profiles */

const ms_profile_t ms_profile_bg96 = {
    .name = "bg96",
    .manufacturer = "Quectel",
    .model = "BG96",
    .revision = "BG96MAR02A07M1G",
    .band = "LTE BAND 28",
    .channel = 9410,
    .rat = MS_RAT_CATM1,
    .quectel = true,
};

const ms_profile_t ms_profile_ec25 = {
    .name = "ec25",
    .manufacturer = "Quectel",
    .model = "EC25",
    .revision = "EC25EFAR06A03M4G",
    .band = "LTE BAND 3",
    .channel = 1650,
    .rat = MS_RAT_LTE,
    .quectel = true,
};

const ms_profile_t ms_profile_generic = {
    .name = "generic",
    .manufacturer = "ModemSim",
    .model = "MS-LTE",
    .revision = "1.0",
    .band = "LTE BAND 3",
    .channel = 1650,
    .rat = MS_RAT_LTE,
    .quectel = false,
};

static const ms_profile_t *const profiles[] = {
    &ms_profile_bg96,
    &ms_profile_ec25,
    &ms_profile_generic,
};

const ms_profile_t *ms_profile_find(const char *name)
{
    for (size_t i = 0; i < sizeof(profiles) / sizeof(profiles[0]); i++) {
        if (strcmp(profiles[i]->name, name) == 0) {
            return profiles[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ helpers */

/* Command results. A value of MS_CME(n) is a "+CME ERROR: n". */
#define R_OK 0
#define R_ERROR (-1)
#define R_NONE (-2) /* the handler sent the final result itself */
#define MS_CME(n) (1000 + (n))

enum {
    CME_NOT_ALLOWED = 3,
    CME_NOT_SUPPORTED = 4,
    CME_SIM_NOT_INSERTED = 10,
    CME_SIM_PIN = 11,
    CME_SIM_PUK = 12,
    CME_SIM_FAILURE = 13,
    CME_BAD_PASSWORD = 16,
    CME_NO_NETWORK = 30,
    CME_BAD_PARAM = 50,
};

typedef enum { T_EXEC, T_SET, T_READ, T_TEST } ctype_t;

static bool time_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void copy_str(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

static void set_baud(ms_modem_t *m, uint32_t baud)
{
    if (m->baud != baud) {
        m->baud = baud;
        if (m->io.set_baud) {
            m->io.set_baud(m->io.ctx, baud);
        }
    }
}

static void tx_flush(ms_modem_t *m)
{
    if (m->tx_len > 0) {
        m->io.write(m->io.ctx, m->tx, m->tx_len);
        m->tx_len = 0;
    }
    m->tx_delayed = false;
    if (m->pending_baud) {
        set_baud(m, m->pending_baud);
        m->pending_baud = 0;
    }
    if (m->pending_data_enter) {
        m->pending_data_enter = false;
        m->data_mode = true;
        if (m->io.data_enter) {
            m->io.data_enter(m->io.ctx);
        }
    }
}

static void tx_put(ms_modem_t *m, const char *s, size_t n)
{
    if (m->tx_len + n > MS_TX_MAX && !m->tx_delayed) {
        m->io.write(m->io.ctx, m->tx, m->tx_len);
        m->tx_len = 0;
    }
    if (n > MS_TX_MAX - m->tx_len) {
        n = MS_TX_MAX - m->tx_len;
    }
    memcpy(m->tx + m->tx_len, s, n);
    m->tx_len += n;
}

/* Release the buffered output: immediately, after the fault delay, or never. */
static void tx_commit(ms_modem_t *m, uint32_t now, bool is_reply)
{
    if (m->cfg.mute) {
        m->tx_len = 0;
        m->tx_delayed = false;
        m->pending_data_enter = false;
        m->pending_baud = 0;
        return;
    }
    if (is_reply && m->cfg.reply_delay_ms > 0) {
        m->tx_delayed = true;
        m->tx_deadline = now + m->cfg.reply_delay_ms;
        return;
    }
    if (!m->tx_delayed) {
        tx_flush(m);
    }
}

/* Information text of a command reply. */
static void out_info(ms_modem_t *m, const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n >= sizeof(buf)) {
        n = sizeof(buf) - 1;
    }
    if (m->verbose) {
        tx_put(m, "\r\n", 2);
    }
    tx_put(m, buf, (size_t)n);
    tx_put(m, "\r\n", 2);
}

/* Result code, for example OK or NO CARRIER. */
static void out_result(ms_modem_t *m, const char *text, int numeric)
{
    if (m->quiet) {
        return;
    }
    if (m->verbose) {
        tx_put(m, "\r\n", 2);
        tx_put(m, text, strlen(text));
        tx_put(m, "\r\n", 2);
    } else {
        char buf[8];
        int n = snprintf(buf, sizeof(buf), "%d\r", numeric);
        tx_put(m, buf, (size_t)n);
    }
}

static const char *cme_text(int code)
{
    switch (code) {
    case CME_NOT_ALLOWED: return "operation not allowed";
    case CME_NOT_SUPPORTED: return "operation not supported";
    case CME_SIM_NOT_INSERTED: return "SIM not inserted";
    case CME_SIM_PIN: return "SIM PIN required";
    case CME_SIM_PUK: return "SIM PUK required";
    case CME_SIM_FAILURE: return "SIM failure";
    case CME_BAD_PASSWORD: return "incorrect password";
    case CME_NO_NETWORK: return "no network service";
    case CME_BAD_PARAM: return "invalid parameter";
    default: return "unknown";
    }
}

static void out_final(ms_modem_t *m, int res)
{
    if (res == R_NONE) {
        return;
    }
    if (res == R_OK) {
        out_result(m, "OK", 0);
    } else if (res >= 1000 && m->cmee != 0 && !m->quiet) {
        char buf[64];
        int n;
        if (m->cmee == 2) {
            n = snprintf(buf, sizeof(buf), "\r\n+CME ERROR: %s\r\n", cme_text(res - 1000));
        } else {
            n = snprintf(buf, sizeof(buf), "\r\n+CME ERROR: %d\r\n", res - 1000);
        }
        tx_put(m, buf, (size_t)n);
    } else {
        out_result(m, "ERROR", 4);
    }
}

/* Unsolicited result code. Not sent in data mode or before boot. */
static void out_urc(ms_modem_t *m, uint32_t now, const char *fmt, ...)
{
    if (!m->booted || m->data_mode) {
        return;
    }
    char buf[120];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n >= sizeof(buf)) {
        n = sizeof(buf) - 1;
    }
    tx_put(m, "\r\n", 2);
    tx_put(m, buf, (size_t)n);
    tx_put(m, "\r\n", 2);
    tx_commit(m, now, false);
    if (!m->cfg.mute && m->io.ring) {
        m->io.ring(m->io.ctx);
    }
}

/* Take the next comma-separated argument. Quotes are removed. */
static char *next_arg(char **p)
{
    char *s = *p;
    if (s == NULL) {
        return NULL;
    }
    while (*s == ' ') {
        s++;
    }
    char *start = s;
    char *end;
    if (*s == '"') {
        start = ++s;
        while (*s && *s != '"') {
            s++;
        }
        end = s;
        if (*s == '"') {
            s++;
        }
        while (*s && *s != ',') {
            s++;
        }
    } else {
        while (*s && *s != ',') {
            s++;
        }
        end = s;
        while (end > start && end[-1] == ' ') {
            end--;
        }
    }
    *p = (*s == ',') ? s + 1 : NULL;
    *end = '\0';
    return start;
}

static bool parse_uint(const char *s, unsigned max, unsigned *out)
{
    if (s == NULL || *s == '\0') {
        return false;
    }
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (*end != '\0' || v > max) {
        return false;
    }
    *out = (unsigned)v;
    return true;
}

/* -------------------------------------------------------------- SIM/network */

static ms_sim_t sim_state(const ms_modem_t *m)
{
    if (m->cfg.sim == MS_SIM_PIN && m->pin_ok) {
        return MS_SIM_READY;
    }
    return m->cfg.sim;
}

/* 0 if the SIM is usable, else the CME error code. */
static int sim_error(const ms_modem_t *m)
{
    switch (sim_state(m)) {
    case MS_SIM_READY: return 0;
    case MS_SIM_ABSENT: return CME_SIM_NOT_INSERTED;
    case MS_SIM_PIN: return CME_SIM_PIN;
    case MS_SIM_PUK: return CME_SIM_PUK;
    default: return CME_SIM_FAILURE;
    }
}

static const char *cpin_text(const ms_modem_t *m)
{
    switch (sim_state(m)) {
    case MS_SIM_READY: return "READY";
    case MS_SIM_PIN: return "SIM PIN";
    case MS_SIM_PUK: return "SIM PUK";
    default: return "NOT INSERTED";
    }
}

static bool reg_ok(uint8_t reg)
{
    return reg == MS_REG_HOME || reg == MS_REG_ROAMING;
}

bool ms_is_registered(const ms_modem_t *m)
{
    return reg_ok(m->reg);
}

bool ms_in_data_mode(const ms_modem_t *m)
{
    return m->data_mode;
}

static bool radio_on(const ms_modem_t *m)
{
    return m->booted && m->cfun == 1 && !m->rf_kill;
}

static void reg_urc(ms_modem_t *m, uint32_t now, const char *name, uint8_t mode)
{
    if (mode == 2 && reg_ok(m->reg)) {
        out_urc(m, now, "+%s: %u,\"%04X\",\"%07lX\",%d", name, m->reg, m->cfg.tac,
                (unsigned long)m->cfg.cell_id, (int)m->profile->rat);
    } else if (mode != 0) {
        out_urc(m, now, "+%s: %u", name, m->reg);
    }
}

static void end_data(ms_modem_t *m, uint32_t now, bool notify_io)
{
    if (!m->data_mode) {
        return;
    }
    m->data_mode = false;
    for (int i = 0; i < MS_MAX_PDP; i++) {
        m->pdp[i].active = false;
    }
    if (notify_io && m->io.data_exit) {
        m->io.data_exit(m->io.ctx);
    }
    out_result(m, "NO CARRIER", 3);
    tx_commit(m, now, false);
}

static void set_reg(ms_modem_t *m, uint8_t reg, uint32_t now)
{
    if (m->reg == reg) {
        return;
    }
    m->reg = reg;
    if (!reg_ok(reg)) {
        end_data(m, now, true);
        for (int i = 0; i < MS_MAX_PDP; i++) {
            m->pdp[i].active = false;
        }
    }
    reg_urc(m, now, "CREG", m->creg_mode);
    reg_urc(m, now, "CGREG", m->cgreg_mode);
    reg_urc(m, now, "CEREG", m->cereg_mode);
}

static uint8_t reg_goal(const ms_modem_t *m)
{
    if (!radio_on(m) || m->cops_dereg || sim_state(m) != MS_SIM_READY) {
        return MS_REG_IDLE;
    }
    if (m->cfg.net == MS_NET_NONE || m->cfg.rssi_dbm <= -113) {
        return MS_REG_SEARCHING;
    }
    switch (m->cfg.net) {
    case MS_NET_ROAMING: return MS_REG_ROAMING;
    case MS_NET_DENIED: return MS_REG_DENIED;
    default: return MS_REG_HOME;
    }
}

/* Move the registration state toward the state that the scenario gives. */
static void reg_eval(ms_modem_t *m, uint32_t now)
{
    uint8_t goal = reg_goal(m);
    if (goal == m->reg) {
        m->reg_pending = false;
        return;
    }
    if (goal == MS_REG_IDLE || goal == MS_REG_SEARCHING || m->cfg.search_ms == 0) {
        m->reg_pending = false;
        set_reg(m, goal, now);
        return;
    }
    if (m->reg_pending && m->reg_pending_goal == goal) {
        return;
    }
    m->reg_pending = true;
    m->reg_pending_goal = goal;
    m->reg_deadline = now + m->cfg.search_ms;
    set_reg(m, MS_REG_SEARCHING, now);
}

static int csq_value(const ms_modem_t *m)
{
    if (!radio_on(m) || m->cfg.net == MS_NET_NONE || m->cfg.rssi_dbm <= -113) {
        return 99;
    }
    int v = (m->cfg.rssi_dbm + 113) / 2;
    return v > 31 ? 31 : v;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static const char *rat_text(ms_rat_t rat)
{
    switch (rat) {
    case MS_RAT_GSM: return "GSM";
    case MS_RAT_UTRAN: return "WCDMA";
    case MS_RAT_CATM1: return "CAT-M1";
    case MS_RAT_NBIOT: return "CAT-NB1";
    default: return "LTE";
    }
}

/* ----------------------------------------------------------------- handlers */

typedef int (*handler_t)(ms_modem_t *m, ctype_t t, char *args, uint32_t now);

static int h_ok(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)m; (void)t; (void)args; (void)now;
    return R_OK;
}

static int h_cgmi(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "%s", m->profile->manufacturer);
    }
    return R_OK;
}

static int h_cgmm(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "%s", m->profile->model);
    }
    return R_OK;
}

static int h_cgmr(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "%s", m->profile->revision);
    }
    return R_OK;
}

static int h_cgsn(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC || t == T_SET) {
        out_info(m, "%s", m->cfg.imei);
    }
    return R_OK;
}

static int h_cimi(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_TEST) {
        return R_OK;
    }
    int err = sim_error(m);
    if (err) {
        return MS_CME(err);
    }
    out_info(m, "%s", m->cfg.imsi);
    return R_OK;
}

static int iccid_reply(ms_modem_t *m, ctype_t t, const char *prefix)
{
    if (t == T_TEST) {
        return R_OK;
    }
    if (sim_state(m) == MS_SIM_ABSENT || sim_state(m) == MS_SIM_FAILURE) {
        return MS_CME(sim_error(m));
    }
    out_info(m, "%s: %s", prefix, m->cfg.iccid);
    return R_OK;
}

static int h_ccid(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    return iccid_reply(m, t, "+CCID");
}

static int h_iccid(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    return iccid_reply(m, t, "+ICCID");
}

static int h_qccid(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    return iccid_reply(m, t, "+QCCID");
}

static int h_cnum(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_TEST) {
        return R_OK;
    }
    int err = sim_error(m);
    if (err) {
        return MS_CME(err);
    }
    if (m->cfg.msisdn[0]) {
        out_info(m, "+CNUM: ,\"%s\",145", m->cfg.msisdn);
    }
    return R_OK;
}

static int h_cpin(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    ms_sim_t s = sim_state(m);
    if (t == T_TEST) {
        return R_OK;
    }
    if (s == MS_SIM_ABSENT || s == MS_SIM_FAILURE) {
        return MS_CME(sim_error(m));
    }
    if (t == T_READ) {
        out_info(m, "+CPIN: %s", cpin_text(m));
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    char *pin = next_arg(&args);
    if (s == MS_SIM_READY) {
        return MS_CME(CME_NOT_ALLOWED);
    }
    if (s == MS_SIM_PUK) {
        return MS_CME(CME_SIM_PUK);
    }
    if (pin == NULL || strcmp(pin, m->cfg.pin) != 0) {
        if (++m->pin_tries >= 3) {
            m->cfg.sim = MS_SIM_PUK;
        }
        return MS_CME(CME_BAD_PASSWORD);
    }
    m->pin_ok = true;
    m->pin_tries = 0;
    out_final(m, R_OK);
    tx_commit(m, now, true);
    out_urc(m, now, "+CPIN: READY");
    reg_eval(m, now);
    return R_NONE;
}

static int h_cfun(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    if (t == T_READ) {
        out_info(m, "+CFUN: %u", m->cfun);
        return R_OK;
    }
    if (t == T_TEST) {
        out_info(m, "+CFUN: (0,1,4),(0-1)");
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned fun, rst = 0;
    char *a = next_arg(&args);
    char *b = next_arg(&args);
    if (!parse_uint(a, 4, &fun) || (fun != 0 && fun != 1 && fun != 4)) {
        return MS_CME(CME_BAD_PARAM);
    }
    if (b != NULL && !parse_uint(b, 1, &rst)) {
        return MS_CME(CME_BAD_PARAM);
    }
    out_final(m, R_OK);
    tx_commit(m, now, true);
    if (rst) {
        ms_reset(m, now);
        return R_NONE;
    }
    m->cfun = (uint8_t)fun;
    reg_eval(m, now);
    return R_NONE;
}

static int h_cmee(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    if (t == T_READ) {
        out_info(m, "+CMEE: %u", m->cmee);
    } else if (t == T_TEST) {
        out_info(m, "+CMEE: (0-2)");
    } else if (t == T_SET) {
        unsigned v;
        if (!parse_uint(next_arg(&args), 2, &v)) {
            return R_ERROR;
        }
        m->cmee = (uint8_t)v;
    } else {
        return R_ERROR;
    }
    return R_OK;
}

static int h_csq(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "+CSQ: %d,99", csq_value(m));
    } else if (t == T_TEST) {
        out_info(m, "+CSQ: (0-31,99),(0-7,99)");
    } else {
        return R_ERROR;
    }
    return R_OK;
}

static int h_cesq(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t != T_EXEC) {
        return t == T_TEST ? R_OK : R_ERROR;
    }
    if (csq_value(m) == 99) {
        out_info(m, "+CESQ: 99,99,255,255,255,255");
    } else {
        out_info(m, "+CESQ: 99,99,255,255,%d,%d", clamp((m->cfg.rsrq_db * 2 + 39), 0, 34),
                 clamp(m->cfg.rsrp_dbm + 140, 0, 97));
    }
    return R_OK;
}

static int reg_cmd(ms_modem_t *m, ctype_t t, char *args, const char *name, uint8_t *mode)
{
    if (t == T_TEST) {
        out_info(m, "+%s: (0-2)", name);
        return R_OK;
    }
    if (t == T_SET) {
        unsigned v;
        if (!parse_uint(next_arg(&args), 2, &v)) {
            return R_ERROR;
        }
        *mode = (uint8_t)v;
        return R_OK;
    }
    if (t != T_READ) {
        return R_ERROR;
    }
    if (*mode == 2 && reg_ok(m->reg)) {
        out_info(m, "+%s: 2,%u,\"%04X\",\"%07lX\",%d", name, m->reg, m->cfg.tac,
                 (unsigned long)m->cfg.cell_id, (int)m->profile->rat);
    } else {
        out_info(m, "+%s: %u,%u", name, *mode, m->reg);
    }
    return R_OK;
}

static int h_creg(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    return reg_cmd(m, t, args, "CREG", &m->creg_mode);
}

static int h_cgreg(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    return reg_cmd(m, t, args, "CGREG", &m->cgreg_mode);
}

static int h_cereg(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    return reg_cmd(m, t, args, "CEREG", &m->cereg_mode);
}

static int h_cops(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    if (t == T_READ) {
        if (reg_ok(m->reg)) {
            out_info(m, "+COPS: 0,0,\"%s\",%d", m->cfg.oper, (int)m->profile->rat);
        } else {
            out_info(m, "+COPS: %d", m->cops_dereg ? 2 : 0);
        }
        return R_OK;
    }
    if (t == T_TEST) {
        if (!radio_on(m)) {
            return MS_CME(CME_NOT_ALLOWED);
        }
        if (csq_value(m) == 99) {
            out_info(m, "+COPS: ,,(0-4),(0-2)");
        } else {
            out_info(m, "+COPS: (%d,\"%s\",\"%s\",\"%s\",%d),,(0-4),(0-2)", reg_ok(m->reg) ? 2 : 1,
                     m->cfg.oper, m->cfg.oper, m->cfg.plmn, (int)m->profile->rat);
        }
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned mode;
    if (!parse_uint(next_arg(&args), 4, &mode)) {
        return MS_CME(CME_BAD_PARAM);
    }
    if (mode == 3) {
        return R_OK; /* format only */
    }
    out_final(m, R_OK);
    tx_commit(m, now, true);
    m->cops_dereg = (mode == 2);
    reg_eval(m, now);
    return R_NONE;
}

static bool attached(const ms_modem_t *m)
{
    return reg_ok(m->reg) && !m->cgatt_detached;
}

static int h_cgatt(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    if (t == T_READ) {
        out_info(m, "+CGATT: %d", attached(m) ? 1 : 0);
        return R_OK;
    }
    if (t == T_TEST) {
        out_info(m, "+CGATT: (0,1)");
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned v;
    if (!parse_uint(next_arg(&args), 1, &v)) {
        return MS_CME(CME_BAD_PARAM);
    }
    if (v == 1 && !reg_ok(m->reg)) {
        return MS_CME(CME_NO_NETWORK);
    }
    m->cgatt_detached = (v == 0);
    if (v == 0) {
        for (int i = 0; i < MS_MAX_PDP; i++) {
            m->pdp[i].active = false;
        }
    }
    (void)now;
    return R_OK;
}

static int h_cgdcont(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    if (t == T_READ) {
        for (int i = 0; i < MS_MAX_PDP; i++) {
            if (m->pdp[i].defined) {
                out_info(m, "+CGDCONT: %d,\"%s\",\"%s\",\"0.0.0.0\",0,0", i + 1, m->pdp[i].type,
                         m->pdp[i].apn);
            }
        }
        return R_OK;
    }
    if (t == T_TEST) {
        out_info(m, "+CGDCONT: (1-%d),\"IP\",,,(0-2),(0-4)", MS_MAX_PDP);
        out_info(m, "+CGDCONT: (1-%d),\"IPV4V6\",,,(0-2),(0-4)", MS_MAX_PDP);
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned cid;
    if (!parse_uint(next_arg(&args), MS_MAX_PDP, &cid) || cid == 0) {
        return MS_CME(CME_BAD_PARAM);
    }
    ms_pdp_t *p = &m->pdp[cid - 1];
    char *type = next_arg(&args);
    char *apn = next_arg(&args);
    if (type == NULL) {
        memset(p, 0, sizeof(*p)); /* AT+CGDCONT=<cid> removes the context */
        return R_OK;
    }
    if (strcmp(type, "IP") != 0 && strcmp(type, "IPV6") != 0 && strcmp(type, "IPV4V6") != 0 &&
        strcmp(type, "PPP") != 0) {
        return MS_CME(CME_BAD_PARAM);
    }
    p->defined = true;
    copy_str(p->type, sizeof(p->type), type);
    copy_str(p->apn, sizeof(p->apn), apn ? apn : "");
    return R_OK;
}

static int h_cgact(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    if (t == T_READ) {
        for (int i = 0; i < MS_MAX_PDP; i++) {
            if (m->pdp[i].defined) {
                out_info(m, "+CGACT: %d,%d", i + 1, m->pdp[i].active ? 1 : 0);
            }
        }
        return R_OK;
    }
    if (t == T_TEST) {
        out_info(m, "+CGACT: (0,1)");
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned state, cid = 1;
    if (!parse_uint(next_arg(&args), 1, &state)) {
        return MS_CME(CME_BAD_PARAM);
    }
    char *c = next_arg(&args);
    if (c != NULL && (!parse_uint(c, MS_MAX_PDP, &cid) || cid == 0)) {
        return MS_CME(CME_BAD_PARAM);
    }
    if (state == 1 && !attached(m)) {
        return MS_CME(CME_NO_NETWORK);
    }
    if (!m->pdp[cid - 1].defined) {
        return MS_CME(CME_BAD_PARAM);
    }
    m->pdp[cid - 1].active = (state == 1);
    return R_OK;
}

static int h_cgpaddr(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_TEST) {
        return R_OK;
    }
    for (int i = 0; i < MS_MAX_PDP; i++) {
        if (m->pdp[i].defined) {
            out_info(m, "+CGPADDR: %d,\"%s\"", i + 1, m->pdp[i].active ? m->cfg.ip : "0.0.0.0");
        }
    }
    return R_OK;
}

/* Start a data call on context <cid>. */
static int dial(ms_modem_t *m, unsigned cid)
{
    m->dial_count++;
    if (cid == 0 || cid > MS_MAX_PDP) {
        return R_ERROR;
    }
    ms_pdp_t *p = &m->pdp[cid - 1];
    bool apn_ok = m->cfg.apn_required[0] == '\0' ||
                  (p->defined && strcmp(p->apn, m->cfg.apn_required) == 0);
    if (!attached(m) || m->cfg.dial_fail || !apn_ok) {
        out_result(m, "NO CARRIER", 3);
        return R_NONE;
    }
    if (!p->defined) {
        p->defined = true;
        copy_str(p->type, sizeof(p->type), "IP");
    }
    p->active = true;
    out_result(m, "CONNECT", 1);
    m->pending_data_enter = true;
    return R_NONE;
}

static int h_cgdata(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    if (t == T_TEST) {
        out_info(m, "+CGDATA: (\"PPP\")");
        return R_OK;
    }
    if (t != T_SET) {
        return R_ERROR;
    }
    unsigned cid = 1;
    char *l2p = next_arg(&args);
    char *c = next_arg(&args);
    if (l2p == NULL || strcmp(l2p, "PPP") != 0) {
        return MS_CME(CME_BAD_PARAM);
    }
    if (c != NULL && !parse_uint(c, MS_MAX_PDP, &cid)) {
        return MS_CME(CME_BAD_PARAM);
    }
    return dial(m, cid);
}

static int h_cpas(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "+CPAS: 0");
    }
    return R_OK;
}

static bool baud_valid(unsigned long baud)
{
    static const uint32_t rates[] = {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        if (rates[i] == baud) {
            return true;
        }
    }
    return false;
}

static int h_ipr(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)now;
    if (t == T_READ) {
        out_info(m, "+IPR: %lu", (unsigned long)m->baud);
    } else if (t == T_TEST) {
        out_info(m, "+IPR: (9600,19200,38400,57600,115200,230400,460800,921600)");
    } else if (t == T_SET) {
        unsigned baud;
        if (!parse_uint(next_arg(&args), 921600, &baud) || !baud_valid(baud)) {
            return MS_CME(CME_BAD_PARAM);
        }
        m->pending_baud = baud; /* the OK goes out at the old bit rate */
    } else {
        return R_ERROR;
    }
    return R_OK;
}

static int h_cmux(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)m; (void)t; (void)args; (void)now;
    return MS_CME(CME_NOT_SUPPORTED);
}

/* Quectel commands */

static int h_qcsq(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t != T_EXEC) {
        return t == T_TEST ? R_OK : R_ERROR;
    }
    if (!reg_ok(m->reg)) {
        out_info(m, "+QCSQ: \"NOSERVICE\"");
    } else {
        out_info(m, "+QCSQ: \"%s\",%d,%d,%d,%d", rat_text(m->profile->rat), m->cfg.rssi_dbm,
                 m->cfg.rsrp_dbm, clamp((m->cfg.sinr_db + 20) * 5, 0, 250), m->cfg.rsrq_db);
    }
    return R_OK;
}

static int h_qnwinfo(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t != T_EXEC) {
        return t == T_TEST ? R_OK : R_ERROR;
    }
    if (!reg_ok(m->reg)) {
        out_info(m, "+QNWINFO: No Service");
    } else {
        out_info(m, "+QNWINFO: \"%s\",\"%s\",\"%s\",%lu", rat_text(m->profile->rat), m->cfg.plmn,
                 m->profile->band, (unsigned long)m->profile->channel);
    }
    return R_OK;
}

static int h_qinistat(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_EXEC) {
        out_info(m, "+QINISTAT: %d", sim_state(m) == MS_SIM_READY ? 3 : 0);
    }
    return R_OK;
}

static int h_qsimstat(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args; (void)now;
    if (t == T_READ) {
        out_info(m, "+QSIMSTAT: 0,%d", sim_state(m) == MS_SIM_ABSENT ? 0 : 1);
    }
    return R_OK;
}

static int h_qpowd(ms_modem_t *m, ctype_t t, char *args, uint32_t now)
{
    (void)args;
    if (t == T_TEST) {
        return R_OK;
    }
    out_final(m, R_OK);
    tx_commit(m, now, true);
    out_urc(m, now, "POWERED DOWN");
    ms_power_off(m);
    return R_NONE;
}

typedef struct {
    const char *name;
    handler_t fn;
    bool quectel;
} command_t;

static const command_t commands[] = {
    {"+CGMI", h_cgmi, false},
    {"+GMI", h_cgmi, false},
    {"+CGMM", h_cgmm, false},
    {"+GMM", h_cgmm, false},
    {"+CGMR", h_cgmr, false},
    {"+GMR", h_cgmr, false},
    {"+CGSN", h_cgsn, false},
    {"+GSN", h_cgsn, false},
    {"+CIMI", h_cimi, false},
    {"+CCID", h_ccid, false},
    {"+ICCID", h_iccid, false},
    {"+CNUM", h_cnum, false},
    {"+CPIN", h_cpin, false},
    {"+CFUN", h_cfun, false},
    {"+CMEE", h_cmee, false},
    {"+CSQ", h_csq, false},
    {"+CESQ", h_cesq, false},
    {"+CREG", h_creg, false},
    {"+CGREG", h_cgreg, false},
    {"+CEREG", h_cereg, false},
    {"+COPS", h_cops, false},
    {"+CGATT", h_cgatt, false},
    {"+CGDCONT", h_cgdcont, false},
    {"+CGACT", h_cgact, false},
    {"+CGPADDR", h_cgpaddr, false},
    {"+CGDATA", h_cgdata, false},
    {"+CPAS", h_cpas, false},
    {"+IPR", h_ipr, false},
    {"+IFC", h_ok, false},
    {"+CMUX", h_cmux, false},
    {"+QCCID", h_qccid, true},
    {"+QCSQ", h_qcsq, true},
    {"+QNWINFO", h_qnwinfo, true},
    {"+QINISTAT", h_qinistat, true},
    {"+QSIMSTAT", h_qsimstat, true},
    {"+QPOWD", h_qpowd, true},
    {"+QCFG", h_ok, true},
    {"+QURCCFG", h_ok, true},
    {"+QICSGP", h_ok, true},
};

/* ------------------------------------------------------------------- parser */

static void session_defaults(ms_modem_t *m)
{
    m->echo = true;
    m->verbose = true;
    m->quiet = false;
    m->cmee = 1;
    m->creg_mode = 0;
    m->cgreg_mode = 0;
    m->cereg_mode = 0;
    m->dtr_mode = 2;
}

static unsigned basic_number(char **p)
{
    unsigned v = 0;
    while (isdigit((unsigned char)**p)) {
        v = v * 10 + (unsigned)(**p - '0');
        (*p)++;
    }
    return v;
}

static int run_extended(ms_modem_t *m, char *cmd, uint32_t now)
{
    char *name = cmd;
    char *args = NULL;
    ctype_t type = T_EXEC;
    char *p = cmd;
    while (*p && *p != '=' && *p != '?') {
        *p = (char)toupper((unsigned char)*p);
        p++;
    }
    if (*p == '?') {
        type = T_READ;
        *p = '\0';
    } else if (*p == '=') {
        *p++ = '\0';
        if (p[0] == '?' && p[1] == '\0') {
            type = T_TEST;
        } else {
            type = T_SET;
            args = p;
        }
    }
    size_t len = strlen(name);
    while (len > 0 && name[len - 1] == ' ') {
        name[--len] = '\0';
    }
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strcmp(commands[i].name, name) == 0) {
            if (commands[i].quectel && !m->profile->quectel) {
                break;
            }
            return commands[i].fn(m, type, args, now);
        }
    }
    return R_ERROR;
}

static int run_dial(ms_modem_t *m, const char *s)
{
    /* Accept D*99#, DT*99#, D*99***<cid># and D*98... */
    unsigned cid = 1;
    while (*s == 'T' || *s == 't' || *s == 'P' || *s == 'p' || *s == ' ') {
        s++;
    }
    if (strncmp(s, "*99", 3) != 0 && strncmp(s, "*98", 3) != 0) {
        m->dial_count++;
        out_result(m, "NO CARRIER", 3);
        return R_NONE;
    }
    const char *hash = strchr(s, '#');
    const char *star = strrchr(s, '*');
    if (hash != NULL && star != NULL && star > s && isdigit((unsigned char)star[1])) {
        cid = (unsigned)atoi(star + 1);
    }
    return dial(m, cid);
}

static void run_line(ms_modem_t *m, char *line, uint32_t now)
{
    char *p = line;
    int res = R_OK;
    m->cmd_count++;
    copy_str(m->last_cmd, sizeof(m->last_cmd), line);

    while (res == R_OK) {
        while (*p == ' ' || *p == ';') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (strchr("+$^#%*", *p) != NULL) {
            /* Extended command: ends at ';' that is not in quotes. */
            char *start = p;
            bool quoted = false;
            while (*p && (quoted || *p != ';')) {
                if (*p == '"') {
                    quoted = !quoted;
                }
                p++;
            }
            if (*p == ';') {
                *p++ = '\0';
            }
            res = run_extended(m, start, now);
            continue;
        }
        char c = (char)toupper((unsigned char)*p++);
        switch (c) {
        case 'E':
            m->echo = basic_number(&p) != 0;
            break;
        case 'V':
            m->verbose = basic_number(&p) != 0;
            break;
        case 'Q':
            m->quiet = basic_number(&p) != 0;
            break;
        case 'Z':
            basic_number(&p);
            session_defaults(m);
            break;
        case 'I':
            basic_number(&p);
            out_info(m, "%s", m->profile->manufacturer);
            out_info(m, "%s", m->profile->model);
            out_info(m, "Revision: %s", m->profile->revision);
            break;
        case 'H':
            basic_number(&p);
            break;
        case 'O':
            basic_number(&p);
            out_result(m, "NO CARRIER", 3);
            res = R_NONE;
            break;
        case 'D':
            res = run_dial(m, p);
            p += strlen(p);
            break;
        case 'S':
            basic_number(&p);
            if (*p == '=') {
                p++;
                basic_number(&p);
            } else if (*p == '?') {
                p++;
                out_info(m, "000");
            }
            break;
        case '&': {
            char sub = (char)toupper((unsigned char)*p);
            if (sub == '\0') {
                res = R_ERROR;
                break;
            }
            p++;
            unsigned v = basic_number(&p);
            if (sub == 'F') {
                session_defaults(m);
            } else if (sub == 'D') {
                m->dtr_mode = (uint8_t)v;
            } else if (sub != 'C' && sub != 'W' && sub != 'K' && sub != 'S') {
                res = R_ERROR;
            }
            break;
        }
        case 'L': case 'M': case 'X': case 'T': case 'P':
            basic_number(&p);
            break;
        default:
            res = R_ERROR;
            break;
        }
    }
    out_final(m, res);
    tx_commit(m, now, true);
}

void ms_rx(ms_modem_t *m, const uint8_t *data, size_t len, uint32_t now)
{
    if (!m->booted || m->data_mode) {
        return;
    }
    for (size_t i = 0; i < len && !m->data_mode; i++) {
        char c = (char)data[i];
        if (m->echo && !m->cfg.mute) {
            m->io.write(m->io.ctx, &data[i], 1);
        }
        if (c == '\r') {
            if (m->line_len >= 2) {
                bool overflow = m->line_overflow;
                m->line[m->line_len] = '\0';
                m->line_len = 0;
                m->line_overflow = false;
                if (overflow) {
                    out_final(m, R_ERROR);
                    tx_commit(m, now, true);
                } else {
                    run_line(m, m->line + 2, now);
                }
            }
            m->line_len = 0;
            m->line_overflow = false;
        } else if (c == '\n') {
            /* ignore */
        } else if (c == 0x08 || c == 0x7f) {
            if (m->line_len > 0) {
                m->line_len--;
            }
        } else if (m->line_len == 0) {
            /* A command line starts with "AT". Other bytes are noise. */
            if (c == 'A' || c == 'a') {
                m->line[m->line_len++] = c;
            }
        } else if (m->line_len == 1) {
            if (c == 'T' || c == 't') {
                m->line[m->line_len++] = c;
            } else if (c != 'A' && c != 'a') {
                m->line_len = 0;
            }
        } else if (m->line_len < MS_LINE_MAX - 1) {
            m->line[m->line_len++] = c;
        } else {
            m->line_overflow = true;
        }
    }
}

/* ---------------------------------------------------------------- lifecycle */

static void config_defaults(ms_config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->sim = MS_SIM_READY;
    copy_str(c->pin, sizeof(c->pin), "1234");
    copy_str(c->imei, sizeof(c->imei), "004999010640000");
    copy_str(c->imsi, sizeof(c->imsi), "001010123456789");
    copy_str(c->iccid, sizeof(c->iccid), "89001010000000000013");
    copy_str(c->msisdn, sizeof(c->msisdn), "+15550100");
    c->net = MS_NET_HOME;
    c->rssi_dbm = -73;
    c->rsrp_dbm = -95;
    c->rsrq_db = -10;
    c->sinr_db = 12;
    copy_str(c->oper, sizeof(c->oper), "ModemSim");
    copy_str(c->plmn, sizeof(c->plmn), "00101");
    c->tac = 0x1A2B;
    c->cell_id = 0x1A2B3C4;
    copy_str(c->ip, sizeof(c->ip), "10.64.64.2");
    c->baud = 115200;
    c->boot_ms = 3000;
    c->search_ms = 2000;
}

void ms_init(ms_modem_t *m, const ms_profile_t *profile, const ms_io_t *io, uint32_t now)
{
    memset(m, 0, sizeof(*m));
    m->profile = profile;
    m->io = *io;
    m->dtr = true;
    config_defaults(&m->cfg);
    m->baud = m->cfg.baud;
    ms_reset(m, now);
    m->reset_count = 0;
}

void ms_set_profile(ms_modem_t *m, const ms_profile_t *profile, uint32_t now)
{
    m->profile = profile;
    ms_reset(m, now);
}

void ms_power_off(ms_modem_t *m)
{
    if (m->data_mode) {
        m->data_mode = false;
        if (m->io.data_exit) {
            m->io.data_exit(m->io.ctx);
        }
    }
    /* Output that is not sent yet is lost, as on a real module. */
    m->tx_len = 0;
    m->tx_delayed = false;
    m->pending_data_enter = false;
    m->pending_baud = 0;
    m->powered = false;
    m->booted = false;
    m->reg = MS_REG_IDLE;
    m->reg_pending = false;
    m->line_len = 0;
    m->line_overflow = false;
    memset(m->pdp, 0, sizeof(m->pdp));
}

void ms_reset(ms_modem_t *m, uint32_t now)
{
    /* Deliver a reply that is complete (for example the OK of AT+CFUN=1,1). */
    if (m->booted && !m->tx_delayed && !m->cfg.mute && m->tx_len > 0) {
        m->io.write(m->io.ctx, m->tx, m->tx_len);
    }
    ms_power_off(m);
    session_defaults(m);
    set_baud(m, m->cfg.baud); /* AT+IPR is not kept through a reset */
    m->powered = true;
    m->cfun = 1;
    m->cops_dereg = false;
    m->cgatt_detached = false;
    m->pin_ok = false;
    m->pin_tries = 0;
    m->boot_deadline = now + m->cfg.boot_ms;
    m->reset_count++;
    ms_tick(m, now);
}

static void boot_complete(ms_modem_t *m, uint32_t now)
{
    m->booted = true;
    if (m->profile->quectel) {
        out_urc(m, now, "RDY");
        out_urc(m, now, "+CFUN: 1");
        if (sim_state(m) != MS_SIM_FAILURE) {
            out_urc(m, now, "+CPIN: %s", cpin_text(m));
        }
    }
    reg_eval(m, now);
}

void ms_tick(ms_modem_t *m, uint32_t now)
{
    if (!m->powered) {
        return;
    }
    if (!m->booted) {
        if (!time_reached(now, m->boot_deadline)) {
            return;
        }
        boot_complete(m, now);
    }
    if (m->tx_delayed && time_reached(now, m->tx_deadline)) {
        if (m->cfg.mute) {
            m->tx_len = 0;
            m->tx_delayed = false;
            m->pending_data_enter = false;
        } else {
            tx_flush(m);
        }
    }
    if (m->reg_pending && time_reached(now, m->reg_deadline)) {
        m->reg_pending = false;
        if (reg_goal(m) == m->reg_pending_goal) {
            set_reg(m, m->reg_pending_goal, now);
        } else {
            reg_eval(m, now);
        }
    }
}

void ms_apply(ms_modem_t *m, uint32_t now)
{
    if (m->cfg.sim != MS_SIM_PIN) {
        m->pin_ok = false;
        m->pin_tries = 0;
    }
    if (m->booted) {
        reg_eval(m, now);
    }
}

void ms_set_rf_kill(ms_modem_t *m, bool kill, uint32_t now)
{
    if (m->rf_kill != kill) {
        m->rf_kill = kill;
        if (m->booted) {
            reg_eval(m, now);
        }
    }
}

void ms_set_dtr(ms_modem_t *m, bool asserted, uint32_t now)
{
    bool dropped = m->dtr && !asserted;
    m->dtr = asserted;
    if (dropped && m->dtr_mode == 2) {
        end_data(m, now, true);
    }
}

bool ms_data_rx(ms_modem_t *m, const uint8_t *data, size_t len, uint32_t now)
{
    if (!m->data_mode || len != 3 || memcmp(data, "+++", 3) != 0) {
        return false;
    }
    m->data_mode = false;
    for (int i = 0; i < MS_MAX_PDP; i++) {
        m->pdp[i].active = false;
    }
    if (m->io.data_exit) {
        m->io.data_exit(m->io.ctx);
    }
    out_result(m, "OK", 0);
    tx_commit(m, now, false);
    return true;
}

void ms_data_closed(ms_modem_t *m, uint32_t now)
{
    end_data(m, now, false);
}

void ms_drop_carrier(ms_modem_t *m, uint32_t now)
{
    end_data(m, now, true);
}

/* ------------------------------------------------------------------ control */

static bool parse_int(const char *s, int lo, int hi, int *out)
{
    char *end;
    if (*s == '\0') {
        return false;
    }
    long v = strtol(s, &end, 10);
    if (*end != '\0' || v < lo || v > hi) {
        return false;
    }
    *out = (int)v;
    return true;
}

static bool parse_bool(const char *s, bool *out)
{
    if (strcmp(s, "1") == 0 || strcmp(s, "true") == 0 || strcmp(s, "on") == 0) {
        *out = true;
    } else if (strcmp(s, "0") == 0 || strcmp(s, "false") == 0 || strcmp(s, "off") == 0) {
        *out = false;
    } else {
        return false;
    }
    return true;
}

static bool parse_choice(const char *s, const char *const *names, int count, int *out)
{
    for (int i = 0; i < count; i++) {
        if (strcmp(s, names[i]) == 0) {
            *out = i;
            return true;
        }
    }
    return false;
}

static bool set_text(char *dst, size_t size, const char *value, bool digits_only)
{
    if (strlen(value) >= size) {
        return false;
    }
    for (const char *p = value; *p; p++) {
        /* Refuse characters that can break an AT reply or the JSON status. */
        if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20 || (unsigned char)*p > 0x7e) {
            return false;
        }
        if (digits_only && !isdigit((unsigned char)*p)) {
            return false;
        }
    }
    copy_str(dst, size, value);
    return true;
}

static const char *const sim_names[] = {"ready", "absent", "pin", "puk", "failure"};
static const char *const net_names[] = {"home", "roaming", "denied", "none"};

bool ms_ctl_set(ms_modem_t *m, const char *key, const char *value, uint32_t now)
{
    ms_config_t *c = &m->cfg;
    int i;
    bool b;
    bool ok = true;

    if (strcmp(key, "action") == 0) {
        if (strcmp(value, "reset") == 0) {
            ms_reset(m, now);
        } else if (strcmp(value, "power_off") == 0) {
            ms_power_off(m);
        } else if (strcmp(value, "drop") == 0) {
            ms_drop_carrier(m, now);
        } else if (strcmp(value, "defaults") == 0) {
            uint32_t baud = c->baud;
            config_defaults(c);
            c->baud = baud; /* the host cannot follow a change of bit rate */
        } else {
            return false;
        }
        ms_apply(m, now);
        return true;
    }
    if (strcmp(key, "profile") == 0) {
        const ms_profile_t *p = ms_profile_find(value);
        if (p == NULL) {
            return false;
        }
        ms_set_profile(m, p, now);
        return true;
    }
    if (strcmp(key, "sim") == 0) {
        ok = parse_choice(value, sim_names, 5, &i);
        if (ok) {
            c->sim = (ms_sim_t)i;
            m->pin_ok = false;
            m->pin_tries = 0;
        }
    } else if (strcmp(key, "net") == 0) {
        ok = parse_choice(value, net_names, 4, &i);
        if (ok) {
            c->net = (ms_net_t)i;
        }
    } else if (strcmp(key, "rssi") == 0) {
        ok = parse_int(value, -140, -30, &c->rssi_dbm);
    } else if (strcmp(key, "rsrp") == 0) {
        ok = parse_int(value, -140, -44, &c->rsrp_dbm);
    } else if (strcmp(key, "rsrq") == 0) {
        ok = parse_int(value, -20, -3, &c->rsrq_db);
    } else if (strcmp(key, "sinr") == 0) {
        ok = parse_int(value, -20, 30, &c->sinr_db);
    } else if (strcmp(key, "boot_ms") == 0) {
        ok = parse_int(value, 0, 120000, &i);
        if (ok) {
            c->boot_ms = (uint32_t)i;
        }
    } else if (strcmp(key, "search_ms") == 0) {
        ok = parse_int(value, 0, 600000, &i);
        if (ok) {
            c->search_ms = (uint32_t)i;
        }
    } else if (strcmp(key, "delay_ms") == 0) {
        ok = parse_int(value, 0, 120000, &i);
        if (ok) {
            c->reply_delay_ms = (uint32_t)i;
        }
    } else if (strcmp(key, "mute") == 0) {
        ok = parse_bool(value, &b);
        if (ok) {
            c->mute = b;
        }
    } else if (strcmp(key, "dial_fail") == 0) {
        ok = parse_bool(value, &b);
        if (ok) {
            c->dial_fail = b;
        }
    } else if (strcmp(key, "rf_kill") == 0) {
        ok = parse_bool(value, &b);
        if (ok) {
            ms_set_rf_kill(m, b, now);
        }
    } else if (strcmp(key, "baud") == 0) {
        ok = parse_int(value, 9600, 921600, &i) && baud_valid((unsigned long)i);
        if (ok) {
            c->baud = (uint32_t)i;
            m->pending_baud = 0;
            set_baud(m, c->baud);
        }
    } else if (strcmp(key, "pin") == 0) {
        ok = value[0] != '\0' && set_text(c->pin, sizeof(c->pin), value, true);
    } else if (strcmp(key, "imei") == 0) {
        ok = set_text(c->imei, sizeof(c->imei), value, true);
    } else if (strcmp(key, "imsi") == 0) {
        ok = set_text(c->imsi, sizeof(c->imsi), value, true);
    } else if (strcmp(key, "iccid") == 0) {
        ok = set_text(c->iccid, sizeof(c->iccid), value, false);
    } else if (strcmp(key, "oper") == 0) {
        ok = set_text(c->oper, sizeof(c->oper), value, false);
    } else if (strcmp(key, "plmn") == 0) {
        ok = set_text(c->plmn, sizeof(c->plmn), value, true);
    } else if (strcmp(key, "apn_required") == 0) {
        ok = set_text(c->apn_required, sizeof(c->apn_required), value, false);
    } else {
        return false;
    }
    if (ok) {
        ms_apply(m, now);
    }
    return ok;
}

static void json_escape(char *dst, size_t size, const char *src)
{
    size_t n = 0;
    for (; *src && n + 2 < size; src++) {
        unsigned char ch = (unsigned char)*src;
        if (ch == '"' || ch == '\\') {
            dst[n++] = '\\';
            dst[n++] = (char)ch;
        } else if (ch >= 0x20 && ch < 0x7f) {
            dst[n++] = (char)ch;
        }
    }
    dst[n] = '\0';
}

int ms_status_json(const ms_modem_t *m, char *buf, size_t size)
{
    const ms_config_t *c = &m->cfg;
    char last[2 * sizeof(m->last_cmd)];
    char apn[2 * sizeof(m->pdp[0].apn)];
    json_escape(last, sizeof(last), m->last_cmd);
    json_escape(apn, sizeof(apn), m->pdp[0].apn);
    return snprintf(buf, size,
        "{\"profile\":\"%s\",\"powered\":%s,\"booted\":%s,\"cfun\":%u,\"rf_kill\":%s,"
        "\"sim\":\"%s\",\"net\":\"%s\",\"reg\":%u,\"registered\":%s,\"data_mode\":%s,"
        "\"rssi\":%d,\"rsrp\":%d,\"rsrq\":%d,\"sinr\":%d,\"csq\":%d,"
        "\"oper\":\"%s\",\"plmn\":\"%s\",\"imei\":\"%s\",\"imsi\":\"%s\",\"iccid\":\"%s\","
        "\"apn\":\"%s\",\"apn_required\":\"%s\","
        "\"baud\":%lu,\"boot_ms\":%lu,\"search_ms\":%lu,\"delay_ms\":%lu,\"mute\":%s,\"dial_fail\":%s,"
        "\"cmd_count\":%lu,\"dial_count\":%lu,\"reset_count\":%lu,\"last_cmd\":\"%s\"}",
        m->profile->name, m->powered ? "true" : "false", m->booted ? "true" : "false", m->cfun,
        m->rf_kill ? "true" : "false", sim_names[sim_state(m)], net_names[c->net], m->reg,
        reg_ok(m->reg) ? "true" : "false", m->data_mode ? "true" : "false",
        c->rssi_dbm, c->rsrp_dbm, c->rsrq_db, c->sinr_db, csq_value(m),
        c->oper, c->plmn, c->imei, c->imsi, c->iccid, apn, c->apn_required,
        (unsigned long)m->baud, (unsigned long)c->boot_ms, (unsigned long)c->search_ms, (unsigned long)c->reply_delay_ms,
        c->mute ? "true" : "false", c->dial_fail ? "true" : "false",
        (unsigned long)m->cmd_count, (unsigned long)m->dial_count, (unsigned long)m->reset_count,
        last);
}
