/*
 * HTTP control interface.
 *   GET  /              control page
 *   GET  /api/status    status as JSON
 *   POST /api/set       key=value pairs (query string or form body)
 * The interface has no authentication. Use it only on a bench network.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"

#include "msim.h"

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static esp_err_t get_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    /* EMBED_TXTFILES adds a NUL terminator: do not send it. */
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start - 1);
}

static esp_err_t get_status(httpd_req_t *req)
{
    static char modem[1700], link[256], board[96], usb[160], gnss[200], out[2600];
    msim_lock();
    ms_status_json(&g_modem, modem, sizeof(modem));
    link_status_json(link, sizeof(link));
    board_status_json(board, sizeof(board));
    usb_status_json(usb, sizeof(usb));
    gnss_status_json(gnss, sizeof(gnss));
    int n = snprintf(out, sizeof(out),
                     "{\"modem\":%s,\"link\":%s,\"pins\":%s,\"usb\":%s,\"gnss\":%s}", modem, link,
                     board, usb, gnss);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, n);
    msim_unlock();
    return err;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = (char)tolower((unsigned char)c);
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

/* Decode application/x-www-form-urlencoded text in place. */
static void url_decode(char *s)
{
    char *w = s;
    while (*s) {
        if (*s == '%' && hex_value(s[1]) >= 0 && hex_value(s[2]) >= 0) {
            *w++ = (char)(hex_value(s[1]) * 16 + hex_value(s[2]));
            s += 3;
        } else {
            *w++ = (*s == '+') ? ' ' : *s;
            s++;
        }
    }
    *w = '\0';
}

/* Apply "k=v&k=v". Returns the first key that is not valid, or NULL. */
static const char *apply_pairs(char *text)
{
    static char bad[32];
    char *save = NULL;
    for (char *pair = strtok_r(text, "&", &save); pair; pair = strtok_r(NULL, "&", &save)) {
        char *value = strchr(pair, '=');
        if (value == NULL) {
            continue;
        }
        *value++ = '\0';
        url_decode(pair);
        url_decode(value);
        msim_lock();
        bool ok = link_set(pair, value) || gnss_set(pair, value) ||
                  ms_ctl_set(&g_modem, pair, value, msim_now());
        msim_unlock();
        if (!ok) {
            snprintf(bad, sizeof(bad), "%s", pair);
            return bad;
        }
    }
    return NULL;
}

static esp_err_t post_set(httpd_req_t *req)
{
    char buf[512];
    const char *bad = NULL;

    if (httpd_req_get_url_query_str(req, buf, sizeof(buf)) == ESP_OK) {
        bad = apply_pairs(buf);
    }
    if (bad == NULL && req->content_len > 0) {
        if (req->content_len >= sizeof(buf)) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long");
        }
        size_t got = 0;
        while (got < req->content_len) {
            int n = httpd_req_recv(req, buf + got, req->content_len - got);
            if (n <= 0) {
                return ESP_FAIL;
            }
            got += (size_t)n;
        }
        buf[got] = '\0';
        bad = apply_pairs(buf);
    }
    if (bad != NULL) {
        char msg[64];
        snprintf(msg, sizeof(msg), "not valid: %s", bad);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    }
    return get_status(req);
}

esp_err_t control_start(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        return err;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = get_index},
        {.uri = "/api/status", .method = HTTP_GET, .handler = get_status},
        {.uri = "/api/set", .method = HTTP_POST, .handler = post_set},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(server, &routes[i]);
    }
    return ESP_OK;
}
