/*
 * Position source for the simulated GNSS receiver.
 *
 * Two sources are possible:
 *   1. A gpsd server on the network. The simulator connects to it as a client
 *      and uses each position report (gpsd JSON protocol, TPV and SKY).
 *   2. The control API: gps_fix, gps_lat, gps_lon, gps_alt, gps_speed,
 *      gps_course, gps_hdop, gps_sats, gps_time. The core handles these keys.
 * While a gpsd server is connected, its reports replace the pushed values.
 *
 * The host reads the position with AT+QGPSLOC, or as NMEA sentences on the
 * USB NMEA interface, after it starts the receiver with AT+QGPS=1.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"

#include "msim.h"

static const char *TAG = "gnss";

static char s_host[64] = CONFIG_MSIM_GPSD_HOST;
static int s_port = CONFIG_MSIM_GPSD_PORT;
static volatile uint32_t s_generation; /* changes when the server setting changes */
static const char *s_state = "off";
static uint32_t s_reports;
static int32_t s_hdop_d = 9;
static int32_t s_sats = 8;

static double number(const cJSON *obj, const char *key, double fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (cJSON_IsNumber(item) && isfinite(item->valuedouble)) ? item->valuedouble : fallback;
}

/* "2026-11-27T03:04:05.000Z" to Unix seconds, 0 if the text is not valid. */
static uint32_t parse_time(const cJSON *obj)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, "time");
    int y, mo, d, h, mi, s;
    if (!cJSON_IsString(item) ||
        sscanf(item->valuestring, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6 || y < 2000 ||
        y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31) {
        return 0;
    }
    /* Days from 1970-01-01 (algorithm of H. Hinnant). */
    y -= mo <= 2;
    int era = y / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(mo > 2 ? mo - 3 : mo + 9) + 2u) / 5u + (unsigned)d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return (uint32_t)(days * 86400 + h * 3600 + mi * 60 + s);
}

static void handle_report(const char *line)
{
    cJSON *obj = cJSON_Parse(line);
    const cJSON *cls = obj ? cJSON_GetObjectItemCaseSensitive(obj, "class") : NULL;
    if (!cJSON_IsString(cls)) {
        cJSON_Delete(obj);
        return;
    }
    if (strcmp(cls->valuestring, "SKY") == 0) {
        double hdop = number(obj, "hdop", -1);
        double used = number(obj, "uSat", -1);
        if (hdop >= 0 && hdop < 99) {
            s_hdop_d = (int32_t)lround(hdop * 10);
        }
        if (used >= 0 && used < 100) {
            s_sats = (int32_t)used;
        }
    } else if (strcmp(cls->valuestring, "TPV") == 0) {
        double lat = number(obj, "lat", NAN);
        double lon = number(obj, "lon", NAN);
        ms_gnss_t g = {0};
        g.fix = number(obj, "mode", 0) >= 2 && !isnan(lat) && !isnan(lon) && fabs(lat) <= 90 &&
                fabs(lon) <= 180;
        if (g.fix) {
            g.lat_udeg = (int32_t)lround(lat * 1e6);
            g.lon_udeg = (int32_t)lround(lon * 1e6);
            g.alt_dm = (int32_t)lround(number(obj, "altMSL", number(obj, "alt", 0)) * 10);
            g.speed_dkmh = (int32_t)lround(number(obj, "speed", 0) * 36); /* m/s to 0.1 km/h */
            g.course_ddeg = (int32_t)lround(number(obj, "track", 0) * 10);
        }
        g.hdop_d = s_hdop_d;
        g.sats = s_sats;
        msim_lock();
        ms_gnss_set(&g_modem, &g, parse_time(obj), msim_now());
        msim_unlock();
        s_reports++;
    }
    cJSON_Delete(obj);
}

static int connect_server(const char *host, int port)
{
    char service[8];
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *res = NULL;
    snprintf(service, sizeof(service), "%d", port);
    if (getaddrinfo(host, service, &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    int fd = socket(res->ai_family, res->ai_socktype, 0);
    if (fd >= 0) {
        struct timeval tv = {.tv_sec = 2};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    return fd;
}

/* Read reports until an error occurs or the server setting changes. */
static void session(int fd, uint32_t generation)
{
    static char line[4096];
    static const char watch[] = "?WATCH={\"enable\":true,\"json\":true}\n";
    size_t len = 0;
    bool skip = false; /* the line is longer than the buffer */
    int idle = 0;
    if (send(fd, watch, sizeof(watch) - 1, 0) < 0) {
        return;
    }
    while (generation == s_generation && idle < 15) {
        char buf[256];
        int n = recv(fd, buf, sizeof(buf), 0);
        if (n == 0) {
            return;
        }
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                return;
            }
            idle++; /* 2 s with no data; gpsd sends a report each second */
            continue;
        }
        idle = 0;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                line[len] = '\0';
                if (!skip && len > 0) {
                    handle_report(line);
                }
                len = 0;
                skip = false;
            } else if (len < sizeof(line) - 1) {
                line[len++] = buf[i];
            } else {
                skip = true;
            }
        }
    }
}

static void gpsd_task(void *arg)
{
    for (;;) {
        char host[sizeof(s_host)];
        msim_lock();
        uint32_t generation = s_generation;
        int port = s_port;
        strlcpy(host, s_host, sizeof(host));
        msim_unlock();
        if (host[0] == '\0') {
            s_state = "off";
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        s_state = "connecting";
        int fd = connect_server(host, port);
        if (fd >= 0) {
            ESP_LOGI(TAG, "Connected to gpsd %s:%d", host, port);
            s_state = "connected";
            session(fd, generation);
            close(fd);
            ESP_LOGW(TAG, "gpsd connection ended");
            /* The position is not known now. */
            msim_lock();
            g_modem.cfg.gnss.fix = false;
            msim_unlock();
        }
        s_state = "connecting";
        for (int i = 0; i < 50 && generation == s_generation; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

void gnss_start(void)
{
    xTaskCreate(gpsd_task, "gpsd", 6144, NULL, 4, NULL);
}

void gnss_poll(void)
{
    static uint32_t last;
    static char nmea[256];
    uint32_t now = msim_now();
    if (now - last < 1000) {
        return;
    }
    last = now;
    msim_lock();
    int n = ms_gnss_nmea(&g_modem, nmea, sizeof(nmea), now);
    msim_unlock();
    if (n > 0) {
        usb_nmea_write(nmea, (size_t)n);
    }
}

/* Called with the lock held. */
bool gnss_set(const char *key, const char *value)
{
    if (strcmp(key, "gpsd_host") == 0) {
        if (strlen(value) >= sizeof(s_host) || strpbrk(value, "\"\\ ") != NULL) {
            return false;
        }
        strlcpy(s_host, value, sizeof(s_host));
    } else if (strcmp(key, "gpsd_port") == 0) {
        char *end;
        long port = strtol(value, &end, 10);
        if (*value == '\0' || *end != '\0' || port < 1 || port > 65535) {
            return false;
        }
        s_port = (int)port;
    } else {
        return false;
    }
    s_generation++;
    return true;
}

int gnss_status_json(char *buf, size_t size)
{
    return snprintf(buf, size, "{\"gpsd\":\"%s\",\"gpsd_host\":\"%s\",\"gpsd_port\":%d,\"reports\":%u}",
                    s_state, s_host, s_port, (unsigned)s_reports);
}
