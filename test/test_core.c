/* Unit tests for the modemsim core. Build and run: make test */
#include "modemsim.h"

#include <stdio.h>
#include <string.h>

static char out[8192];
static size_t out_len;
static int data_enter_count, data_exit_count, ring_count;
static int failures, checks;

static void w(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (out_len + n < sizeof(out)) {
        memcpy(out + out_len, d, n);
        out_len += n;
        out[out_len] = '\0';
    }
}
static uint32_t last_baud;
static size_t baud_at_len;
static void sb(void *ctx, uint32_t baud) { (void)ctx; last_baud = baud; baud_at_len = out_len; }
static void de(void *ctx) { (void)ctx; data_enter_count++; }
static void dx(void *ctx) { (void)ctx; data_exit_count++; }
static void rg(void *ctx) { (void)ctx; ring_count++; }

static const ms_io_t io = {.write = w, .data_enter = de, .data_exit = dx, .ring = rg, .set_baud = sb};
static ms_modem_t m;
static uint32_t now;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d: %s\n   output: [%s]\n", __FILE__, __LINE__, #cond, out); } } while (0)
#define HAS(s) CHECK(strstr(out, s) != NULL)
#define HAS_NOT(s) CHECK(strstr(out, s) == NULL)
#define IS(s) CHECK(strcmp(out, s) == 0)

static void clear(void) { out_len = 0; out[0] = '\0'; }

static void advance(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i += 10) {
        now += 10;
        ms_tick(&m, now);
    }
}

static void at(const char *cmd)
{
    clear();
    ms_rx(&m, (const uint8_t *)cmd, strlen(cmd), now);
    ms_rx(&m, (const uint8_t *)"\r", 1, now);
}

/* New modem, booted and registered, echo off. */
static void start(const ms_profile_t *p)
{
    now = 0x7ffffff0u * 2u; /* near the wrap of the 32-bit time */
    data_enter_count = data_exit_count = ring_count = 0;
    ms_init(&m, p, &io, now);
    advance(m.cfg.boot_ms + m.cfg.search_ms + 50);
    at("ATE0");
    clear();
}

static void test_boot(void)
{
    now = 1000;
    clear();
    ms_init(&m, &ms_profile_bg96, &io, now);
    ms_rx(&m, (const uint8_t *)"AT\r", 3, now); /* not booted: no reply */
    IS("");
    advance(2900);
    IS("");
    advance(200);
    HAS("\r\nRDY\r\n");
    HAS("\r\n+CPIN: READY\r\n");
    CHECK(m.reg == MS_REG_SEARCHING);
    advance(2100);
    CHECK(m.reg == MS_REG_HOME);
    CHECK(ring_count >= 3);
}

static void test_basic(void)
{
    start(&ms_profile_bg96);
    at("AT");
    IS("\r\nOK\r\n");
    at("ATE1");
    at("AT");
    IS("AT\r\r\nOK\r\n");
    at("ATE0V1Q0");
    IS("ATE0V1Q0\r\r\nOK\r\n");
    at("ATI");
    IS("\r\nQuectel\r\n\r\nBG96\r\n\r\nRevision: BG96MAR02A07M1G\r\n\r\nOK\r\n");
    at("AT+CGMM");
    IS("\r\nBG96\r\n\r\nOK\r\n");
    at("at+cgsn");
    HAS("004999010640000");
    at("AT+NOSUCH");
    IS("\r\nERROR\r\n");
    at("ATV0");
    IS("0\r");
    at("AT+CSQ");
    IS("+CSQ: 20,99\r\n0\r");
    at("AT+NOSUCH");
    IS("4\r");
    at("ATV1");
    at("ATQ1");
    IS("");
    at("ATQ0");
    IS("\r\nOK\r\n");
    at("AT&F&D2&C1");
    HAS("OK");
    at("ATE0");
    /* noise before the AT prefix is ignored */
    clear();
    ms_rx(&m, (const uint8_t *)"+++\x7e\xff}#AT\r", 11, now);
    IS("\r\nOK\r\n");
    /* backspace */
    at("AT+CSX\bQ");
    HAS("+CSQ:");
    /* line too long */
    clear();
    ms_rx(&m, (const uint8_t *)"AT", 2, now);
    for (int i = 0; i < 400; i++) {
        ms_rx(&m, (const uint8_t *)"X", 1, now);
    }
    ms_rx(&m, (const uint8_t *)"\r", 1, now);
    IS("\r\nERROR\r\n");
    at("AT");
    IS("\r\nOK\r\n");
}

static void test_registration(void)
{
    start(&ms_profile_bg96);
    at("AT+CREG=1;+CEREG=2");
    IS("\r\nOK\r\n");
    at("AT+CEREG?");
    IS("\r\n+CEREG: 2,1,\"1A2B\",\"1A2B3C4\",8\r\n\r\nOK\r\n");
    at("AT+CREG?");
    IS("\r\n+CREG: 1,1\r\n\r\nOK\r\n");
    at("AT+COPS?");
    IS("\r\n+COPS: 0,0,\"ModemSim\",8\r\n\r\nOK\r\n");
    at("AT+CGATT?");
    HAS("+CGATT: 1");
    at("AT+QCSQ");
    IS("\r\n+QCSQ: \"CAT-M1\",-73,-95,160,-10\r\n\r\nOK\r\n");
    at("AT+QNWINFO");
    HAS("\"CAT-M1\",\"00101\",\"LTE BAND 28\",9410");
    at("AT+CESQ");
    IS("\r\n+CESQ: 99,99,255,255,19,45\r\n\r\nOK\r\n");

    /* coverage loss gives URCs and CSQ 99 */
    clear();
    CHECK(ms_ctl_set(&m, "net", "none", now));
    IS("\r\n+CREG: 2\r\n\r\n+CEREG: 2\r\n");
    at("AT+CSQ");
    HAS("+CSQ: 99,99");
    at("AT+COPS?");
    HAS("+COPS: 0\r\n");
    at("AT+QCSQ");
    HAS("NOSERVICE");

    /* coverage returns as roaming after the search time */
    clear();
    CHECK(ms_ctl_set(&m, "net", "roaming", now));
    advance(1900);
    IS("");
    advance(200);
    IS("\r\n+CREG: 5\r\n\r\n+CEREG: 5,\"1A2B\",\"1A2B3C4\",8\r\n");

    /* denied */
    clear();
    ms_ctl_set(&m, "net", "denied", now);
    advance(2100);
    HAS("+CREG: 3");
    CHECK(!ms_is_registered(&m));
    at("AT+CGATT=1");
    IS("\r\n+CME ERROR: 30\r\n");

    /* signal level */
    ms_ctl_set(&m, "net", "home", now);
    advance(2100);
    CHECK(ms_ctl_set(&m, "rssi", "-51", now));
    at("AT+CSQ");
    HAS("+CSQ: 31,99");
    ms_ctl_set(&m, "rssi", "-113", now);
    CHECK(m.reg == MS_REG_SEARCHING);
    CHECK(!ms_ctl_set(&m, "rssi", "5", now));
    CHECK(!ms_ctl_set(&m, "nokey", "5", now));

    /* AT+CFUN and AT+COPS=2 */
    ms_ctl_set(&m, "rssi", "-80", now);
    advance(2100);
    CHECK(ms_is_registered(&m));
    at("AT+CFUN=4");
    HAS("OK");
    CHECK(m.reg == MS_REG_IDLE);
    at("AT+CFUN?");
    HAS("+CFUN: 4");
    at("AT+CFUN=1");
    advance(2100);
    CHECK(ms_is_registered(&m));
    at("AT+COPS=2");
    CHECK(m.reg == MS_REG_IDLE);
    at("AT+COPS=0");
    advance(2100);
    CHECK(ms_is_registered(&m));

    /* W_DISABLE# */
    ms_set_rf_kill(&m, true, now);
    CHECK(m.reg == MS_REG_IDLE);
    ms_set_rf_kill(&m, false, now);
    advance(2100);
    CHECK(ms_is_registered(&m));
}

static void test_sim(void)
{
    start(&ms_profile_bg96);
    at("AT+CPIN?");
    IS("\r\n+CPIN: READY\r\n\r\nOK\r\n");
    at("AT+CIMI");
    IS("\r\n001010123456789\r\n\r\nOK\r\n");
    at("AT+QCCID");
    HAS("+QCCID: 89001010000000000013");

    ms_ctl_set(&m, "sim", "absent", now);
    CHECK(m.reg == MS_REG_IDLE);
    at("AT+CPIN?");
    IS("\r\n+CME ERROR: 10\r\n");
    at("AT+CMEE=2");
    at("AT+CIMI");
    IS("\r\n+CME ERROR: SIM not inserted\r\n");
    at("AT+CMEE=0");
    at("AT+CIMI");
    IS("\r\nERROR\r\n");
    at("AT+CMEE=1");

    ms_ctl_set(&m, "sim", "pin", now);
    at("AT+CPIN?");
    HAS("+CPIN: SIM PIN");
    at("AT+CIMI");
    HAS("+CME ERROR: 11");
    at("AT+CPIN=\"0000\"");
    HAS("+CME ERROR: 16");
    at("AT+CPIN=\"1234\"");
    IS("\r\nOK\r\n\r\n+CPIN: READY\r\n");
    at("AT+CPIN?");
    HAS("+CPIN: READY");
    advance(2100);
    CHECK(ms_is_registered(&m));

    /* three wrong PINs give PUK */
    ms_ctl_set(&m, "sim", "pin", now);
    at("AT+CPIN=1");
    at("AT+CPIN=2");
    at("AT+CPIN=3");
    at("AT+CPIN?");
    HAS("+CPIN: SIM PUK");

    /* the boot URC shows the SIM state */
    ms_ctl_set(&m, "sim", "absent", now);
    clear();
    ms_ctl_set(&m, "action", "reset", now);
    advance(3100);
    HAS("+CPIN: NOT INSERTED");
}

static void test_data(void)
{
    start(&ms_profile_bg96);
    at("AT+CGDCONT=1,\"IP\",\"telstra.internet\"");
    IS("\r\nOK\r\n");
    at("AT+CGDCONT?");
    IS("\r\n+CGDCONT: 1,\"IP\",\"telstra.internet\",\"0.0.0.0\",0,0\r\n\r\nOK\r\n");
    at("AT+CGDCONT=9,\"IP\",\"x\"");
    HAS("+CME ERROR: 50");

    at("ATD*99***1#");
    IS("\r\nCONNECT\r\n");
    CHECK(ms_in_data_mode(&m));
    CHECK(data_enter_count == 1);

    /* bytes in data mode are not commands */
    clear();
    ms_rx(&m, (const uint8_t *)"AT\r", 3, now);
    IS("");
    CHECK(!ms_data_rx(&m, (const uint8_t *)"\x7e\xff\x7d", 3, now));

    /* host ends PPP */
    ms_data_closed(&m, now);
    IS("\r\nNO CARRIER\r\n");
    CHECK(!ms_in_data_mode(&m));
    CHECK(data_exit_count == 0);

    /* +++ escape */
    at("ATD*99#");
    CHECK(ms_in_data_mode(&m));
    clear();
    CHECK(ms_data_rx(&m, (const uint8_t *)"+++", 3, now));
    IS("\r\nOK\r\n");
    CHECK(data_exit_count == 1);
    at("ATH");
    IS("\r\nOK\r\n");

    /* network loss in a data session */
    at("AT+CEREG=1");
    at("AT+CGDATA=\"PPP\",1");
    IS("\r\nCONNECT\r\n");
    clear();
    ms_ctl_set(&m, "net", "none", now);
    IS("\r\nNO CARRIER\r\n\r\n+CEREG: 2\r\n");
    CHECK(data_exit_count == 2);

    /* dial with no registration */
    at("ATD*99#");
    IS("\r\nNO CARRIER\r\n");
    CHECK(!ms_in_data_mode(&m));
    ms_ctl_set(&m, "net", "home", now);
    advance(2100);

    /* DTR drop ends the session */
    at("ATD*99#");
    CHECK(ms_in_data_mode(&m));
    clear();
    ms_set_dtr(&m, false, now);
    HAS("NO CARRIER");
    CHECK(data_exit_count == 3);
    ms_set_dtr(&m, true, now);

    /* faults: dial_fail, apn_required, drop */
    ms_ctl_set(&m, "dial_fail", "1", now);
    at("ATD*99#");
    IS("\r\nNO CARRIER\r\n");
    ms_ctl_set(&m, "dial_fail", "0", now);
    ms_ctl_set(&m, "apn_required", "internet", now);
    at("ATD*99#");
    IS("\r\nNO CARRIER\r\n");
    at("AT+CGDCONT=1,\"IP\",\"internet\"");
    at("ATD*99#");
    IS("\r\nCONNECT\r\n");
    at("AT+CGPADDR"); /* data mode: no reply */
    IS("");
    clear();
    CHECK(ms_ctl_set(&m, "action", "drop", now));
    IS("\r\nNO CARRIER\r\n");
    CHECK(data_exit_count == 4);
    at("ATD12345");
    IS("\r\nNO CARRIER\r\n");
    CHECK(m.dial_count == 9);
}

static void test_faults(void)
{
    start(&ms_profile_bg96);
    ms_ctl_set(&m, "delay_ms", "500", now);
    at("AT+CSQ");
    IS("");
    advance(400);
    IS("");
    advance(200);
    HAS("+CSQ: 20,99");
    /* CONNECT is delayed, and data mode starts only after CONNECT */
    at("ATD*99#");
    CHECK(!ms_in_data_mode(&m));
    advance(600);
    IS("\r\nCONNECT\r\n");
    CHECK(ms_in_data_mode(&m));
    ms_data_closed(&m, now);
    ms_ctl_set(&m, "delay_ms", "0", now);

    ms_ctl_set(&m, "mute", "1", now);
    at("ATE1");
    at("AT+CSQ");
    advance(1000);
    IS("");
    clear();
    ms_ctl_set(&m, "net", "none", now);
    IS("");
    ms_ctl_set(&m, "mute", "0", now);
    at("AT");
    IS("AT\r\r\nOK\r\n");
}

static void test_baud(void)
{
    start(&ms_profile_bg96);
    at("AT+IPR?");
    IS("\r\n+IPR: 115200\r\n\r\nOK\r\n");
    at("AT+IPR=460800");
    IS("\r\nOK\r\n");
    CHECK(last_baud == 460800);
    CHECK(baud_at_len == out_len); /* the OK was written before the change */
    at("AT+IPR?");
    HAS("+IPR: 460800");
    at("AT+IPR=12345");
    HAS("+CME ERROR: 50");
    /* a delayed reply delays the change */
    ms_ctl_set(&m, "delay_ms", "300", now);
    at("AT+IPR=921600");
    CHECK(last_baud == 460800);
    advance(400);
    CHECK(last_baud == 921600);
    ms_ctl_set(&m, "delay_ms", "0", now);
    /* a reset goes back to the configured rate */
    ms_reset(&m, now);
    CHECK(last_baud == 115200);
    advance(5200);
    CHECK(ms_ctl_set(&m, "baud", "230400", now));
    CHECK(last_baud == 230400 && m.cfg.baud == 230400);
    CHECK(!ms_ctl_set(&m, "baud", "1234", now));
    ms_ctl_set(&m, "action", "defaults", now);
    CHECK(m.cfg.baud == 230400);
}

static void test_reset(void)
{
    start(&ms_profile_bg96);
    at("AT+CEREG=2");
    at("ATD*99#");
    CHECK(ms_in_data_mode(&m));
    clear();
    ms_reset(&m, now);
    CHECK(data_exit_count == 1);
    CHECK(!ms_in_data_mode(&m));
    at("AT");
    IS("");
    advance(3100);
    HAS("RDY");
    at("AT+CEREG?"); /* session settings are back to the defaults, echo is on */
    HAS("+CEREG: 0,");

    at("AT+CFUN=1,1");
    HAS("OK");
    CHECK(!m.booted);
    advance(5200);
    CHECK(ms_is_registered(&m));

    at("AT+QPOWD");
    HAS("OK");
    HAS("POWERED DOWN");
    CHECK(!m.powered);
    advance(10000);
    at("AT");
    IS("");
    ms_reset(&m, now);
    advance(5200);
    CHECK(ms_is_registered(&m));
}

static void test_profiles(void)
{
    start(&ms_profile_generic);
    at("AT+QCSQ");
    IS("\r\nERROR\r\n");
    at("AT+CGMI");
    HAS("ModemSim");
    CHECK(ms_ctl_set(&m, "profile", "ec25", now));
    advance(5200);
    at("ATE0");
    at("AT+CGMM");
    HAS("EC25");
    at("AT+COPS?");
    HAS(",7\r\n");
    CHECK(!ms_ctl_set(&m, "profile", "nokia", now));
    CHECK(ms_profile_find("bg96") == &ms_profile_bg96);
}

static void test_control(void)
{
    char json[1024];
    start(&ms_profile_bg96);
    at("AT+CGDCONT=1,\"IP\",\"my.apn\"");
    CHECK(ms_ctl_set(&m, "oper", "Test Net", now));
    CHECK(!ms_ctl_set(&m, "oper", "bad\"quote", now));
    CHECK(!ms_ctl_set(&m, "imei", "12ab", now));
    CHECK(ms_ctl_set(&m, "imei", "490154203237518", now));
    int n = ms_status_json(&m, json, sizeof(json));
    CHECK(n > 0 && (size_t)n < sizeof(json));
    CHECK(strstr(json, "\"oper\":\"Test Net\"") != NULL);
    CHECK(strstr(json, "\"apn\":\"my.apn\"") != NULL);
    CHECK(strstr(json, "\"registered\":true") != NULL);
    CHECK(strstr(json, "\"last_cmd\":\"+CGDCONT=1,\\\"IP\\\",\\\"my.apn\\\"\"") != NULL);
    CHECK(ms_ctl_set(&m, "action", "defaults", now));
    CHECK(strcmp(m.cfg.oper, "ModemSim") == 0);
    CHECK(!ms_ctl_set(&m, "action", "explode", now));
}

int main(void)
{
    test_boot();
    test_basic();
    test_registration();
    test_sim();
    test_data();
    test_faults();
    test_baud();
    test_reset();
    test_profiles();
    test_control();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
