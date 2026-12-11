/*
 * Cardputer ADV Wi-Fi COM1 Hayes Modem (0x3F8..0x3FF)
 * Supports AT, ATE0/1, ATI, ATZ, AT&V, AT+WIFI=ssid,pass, ATDT host:port, +++, ATH.
 * Lazy-initializes ESP-IDF Wi-Fi only on connect so idle/DOS/Linux/Win32 SRAM is untouched!
 */
#include "hal_adv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef ESP_PLATFORM
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "nvs.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include <fcntl.h>
#include <errno.h>
#endif

#define COM1_BASE     0x3F8
#define UART_LSR_DR   0x01
#define UART_LSR_THRE 0x20
#define UART_LSR_TEMT 0x40
#define UART_MSR_CTS  0x10
#define UART_MSR_DSR  0x20
#define UART_MSR_DCD  0x80

static uint8_t  s_ier = 0, s_lcr = 0, s_mcr = 0, s_scr = 0;
static uint16_t s_div = 12;

static bool     s_echo = true;
static bool     s_cmd_mode = true;
static uint8_t  s_plus_cnt = 0;
static char     s_cmd[96];
static uint8_t  s_cmd_len = 0;

static uint8_t  s_rx[256];
static uint8_t  s_rx_head = 0, s_rx_tail = 0;

static char     s_ssid[33] = "";
static char     s_pass[65] = "";
static bool     s_wifi_inited = false;
static bool     s_wifi_connected = false;
static int      s_sock = -1;

static bool rx_empty(void) { return s_rx_head == s_rx_tail; }
static bool rx_full(void)  { return (uint8_t)(s_rx_head + 1) == s_rx_tail; }
static void rx_clear(void) { s_rx_head = s_rx_tail = 0; }
static void rx_push(uint8_t b) { if (!rx_full()) s_rx[s_rx_head++] = b; }
static int  rx_pop(void) { return rx_empty() ? -1 : (int)s_rx[s_rx_tail++]; }

static void queue_str(const char *s)
{
    while (s && *s) rx_push((uint8_t)*s++);
}

static void reply_line(const char *s)
{
    queue_str("\r\n");
    queue_str(s);
    queue_str("\r\n");
}

static void load_wifi_creds(void)
{
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if (nvs_open("adv_wifi", NVS_READONLY, &h) == ESP_OK) {
        size_t l1 = sizeof(s_ssid), l2 = sizeof(s_pass);
        nvs_get_str(h, "ssid", s_ssid, &l1);
        nvs_get_str(h, "pass", s_pass, &l2);
        nvs_close(h);
    }
#endif
    /* Optional /sd/wifi.cfg override: ssid=MyNet\npass=Secret\n */
    FILE *fp = fopen("/sd/wifi.cfg", "r");
    if (fp) {
        char line[96];
        while (fgets(line, sizeof(line), fp)) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "ssid=", 5) == 0) {
                snprintf(s_ssid, sizeof(s_ssid), "%.32s", line + 5);
            } else if (strncmp(line, "pass=", 5) == 0) {
                snprintf(s_pass, sizeof(s_pass), "%.64s", line + 5);
            }
        }
        fclose(fp);
    }
}

bool hal_wifi_save_creds_nvs(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return false;
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", pass ? pass : "");
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if (nvs_open("adv_wifi", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e1 = nvs_set_str(h, "ssid", s_ssid);
    esp_err_t e2 = nvs_set_str(h, "pass", s_pass);
    esp_err_t e3 = (e1 == ESP_OK && e2 == ESP_OK) ? nvs_commit(h) : ESP_FAIL;
    nvs_close(h);
    return (e3 == ESP_OK);
#else
    return true;
#endif
}

#ifdef ESP_PLATFORM
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_wifi_connected = true;
    }
}

static bool ensure_wifi_connected(void)
{
    if (hal_adv_is_qemu()) return false;
    if (!s_ssid[0]) return false;
    if (s_wifi_connected) return true;

    if (!s_wifi_inited) {
        esp_netif_init();
        esp_event_loop_create_default();
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&cfg) != ESP_OK) return false;
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);
        s_wifi_inited = true;
    }

    wifi_config_t wcfg;
    memset(&wcfg, 0, sizeof(wcfg));
    strncpy((char *)wcfg.sta.ssid, s_ssid, sizeof(wcfg.sta.ssid) - 1);
    strncpy((char *)wcfg.sta.password, s_pass, sizeof(wcfg.sta.password) - 1);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wcfg);
    esp_wifi_start();
    esp_wifi_connect();

    uint64_t t0 = hal_time_us();
    while (!s_wifi_connected && (hal_time_us() - t0) < 6000000ULL) {
        hal_sleep_ms(100);
    }
    return s_wifi_connected;
}
#endif

static void close_socket(void)
{
#ifdef ESP_PLATFORM
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }
#else
    s_sock = -1;
#endif
    s_cmd_mode = true;
}

static void dial_host(const char *arg)
{
    while (*arg == ' ' || *arg == 'T' || *arg == 't' || *arg == 'P' || *arg == 'p') arg++;
    if (!*arg) { reply_line("ERROR"); return; }

    char host[64];
    int port = 23;
    const char *colon = strchr(arg, ':');
    if (colon) {
        size_t hl = (size_t)(colon - arg);
        if (hl >= sizeof(host)) hl = sizeof(host) - 1;
        memcpy(host, arg, hl);
        host[hl] = '\0';
        port = atoi(colon + 1);
        if (port <= 0 || port > 65535) port = 23;
    } else {
        snprintf(host, sizeof(host), "%.63s", arg);
    }

#ifdef ESP_PLATFORM
    if (!ensure_wifi_connected()) {
        reply_line("NO CARRIER");
        return;
    }
    struct addrinfo hints = { 0 }, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%d", port);
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        reply_line("NO CARRIER");
        return;
    }
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        reply_line("NO CARRIER");
        return;
    }
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        freeaddrinfo(res);
        reply_line("NO CARRIER");
        return;
    }
    freeaddrinfo(res);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    s_sock = fd;
    s_cmd_mode = false;
    s_plus_cnt = 0;
    reply_line("CONNECT 9600");
#else
    (void)host; (void)port;
    reply_line("NO CARRIER");
#endif
}

static void exec_at_command(const char *cmd)
{
    if (strncasecmp(cmd, "AT+WIFI=", 8) == 0) {
        const char *p = cmd + 8;
        const char *comma = strchr(p, ',');
        if (!comma) { reply_line("ERROR"); return; }
        char ss[33], pw[65];
        size_t sl = (size_t)(comma - p);
        if (sl >= sizeof(ss)) sl = sizeof(ss) - 1;
        memcpy(ss, p, sl); ss[sl] = '\0';
        snprintf(pw, sizeof(pw), "%s", comma + 1);
        reply_line(hal_wifi_save_creds_nvs(ss, pw) ? "OK" : "ERROR");
        return;
    }
    if (strncasecmp(cmd, "ATD", 3) == 0) {
        dial_host(cmd + 3);
        return;
    }
    if (strcasecmp(cmd, "ATI") == 0) {
        reply_line("Cardputer ADV Wi-Fi Hayes Modem 9600");
        reply_line("OK");
        return;
    }
    if (strcasecmp(cmd, "AT&V") == 0) {
        char st[80];
        hal_wifi_status_str(st, sizeof(st));
        reply_line(st);
        reply_line("OK");
        return;
    }
    if (strcasecmp(cmd, "ATE0") == 0) { s_echo = false; reply_line("OK"); return; }
    if (strcasecmp(cmd, "ATE1") == 0) { s_echo = true;  reply_line("OK"); return; }
    if (strcasecmp(cmd, "ATH") == 0 || strcasecmp(cmd, "ATH0") == 0) {
        close_socket();
        reply_line("OK");
        return;
    }
    if (strcasecmp(cmd, "ATZ") == 0) {
        close_socket();
        s_echo = true;
        reply_line("OK");
        return;
    }
    if (strncasecmp(cmd, "AT", 2) == 0) {
        reply_line("OK");
        return;
    }
    reply_line("ERROR");
}

void hal_wifi_modem_init(void)
{
    s_ier = s_lcr = s_mcr = s_scr = 0;
    s_div = 12;
    s_echo = true;
    s_cmd_mode = true;
    s_cmd_len = 0;
    s_plus_cnt = 0;
    rx_clear();
    close_socket();
    load_wifi_creds();
}

void hal_wifi_modem_deinit(void)
{
    close_socket();
#ifdef ESP_PLATFORM
    if (s_wifi_inited) {
        esp_wifi_stop();
        esp_wifi_deinit();
        s_wifi_inited = false;
        s_wifi_connected = false;
    }
#endif
}

void hal_wifi_modem_poll(void)
{
#ifdef ESP_PLATFORM
    if (!s_cmd_mode && s_sock >= 0) {
        uint8_t buf[32];
        int n = recv(s_sock, buf, sizeof(buf), MSG_DONTWAIT);
        if (n > 0) {
            for (int i = 0; i < n && !rx_full(); i++) rx_push(buf[i]);
        } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            close_socket();
            reply_line("NO CARRIER");
        }
    }
#endif
}

bool hal_wifi_modem_port(uint16_t port)
{
    return (port >= COM1_BASE && port <= COM1_BASE + 7);
}

void hal_wifi_modem_write(uint16_t port, uint8_t value)
{
    uint8_t reg = (uint8_t)(port - COM1_BASE);
    if ((s_lcr & 0x80) && reg <= 1) {
        if (reg == 0) s_div = (uint16_t)((s_div & 0xFF00) | value);
        else          s_div = (uint16_t)((s_div & 0x00FF) | ((uint16_t)value << 8));
        return;
    }
    switch (reg) {
        case 0:
            if (s_cmd_mode) {
                if (s_echo) rx_push(value);
                if (value == '\r' || value == '\n') {
                    if (s_cmd_len > 0) {
                        s_cmd[s_cmd_len] = '\0';
                        exec_at_command(s_cmd);
                        s_cmd_len = 0;
                    }
                } else if (value == '\b' || value == 0x7F) {
                    if (s_cmd_len > 0) s_cmd_len--;
                } else if (s_cmd_len + 1 < sizeof(s_cmd) && value >= 32) {
                    s_cmd[s_cmd_len++] = (char)value;
                }
            } else {
                if (value == '+') {
                    s_plus_cnt++;
                    if (s_plus_cnt >= 3) {
                        s_plus_cnt = 0;
                        s_cmd_mode = true;
                        reply_line("OK");
                        return;
                    }
                } else {
                    s_plus_cnt = 0;
                }
#ifdef ESP_PLATFORM
                if (s_sock >= 0) {
                    send(s_sock, &value, 1, 0);
                }
#endif
            }
            break;
        case 1: s_ier = value; break;
        case 2: if (value & 0x02) rx_clear(); break;
        case 3: s_lcr = value; break;
        case 4: s_mcr = value; break;
        case 7: s_scr = value; break;
        default: break;
    }
}

uint8_t hal_wifi_modem_read(uint16_t port)
{
    uint8_t reg = (uint8_t)(port - COM1_BASE);
    if ((s_lcr & 0x80) && reg <= 1) {
        return (reg == 0) ? (uint8_t)(s_div & 0xFF) : (uint8_t)(s_div >> 8);
    }
    switch (reg) {
        case 0: { int v = rx_pop(); return v < 0 ? 0 : (uint8_t)v; }
        case 1: return s_ier;
        case 2: return rx_empty() ? 0x01 : 0x04;
        case 3: return s_lcr;
        case 4: return s_mcr;
        case 5: return (uint8_t)((rx_empty() ? 0 : UART_LSR_DR) | UART_LSR_THRE | UART_LSR_TEMT);
        case 6: return (uint8_t)(UART_MSR_CTS | UART_MSR_DSR | (!s_cmd_mode ? UART_MSR_DCD : 0));
        case 7: return s_scr;
        default: return 0xFF;
    }
}

bool hal_wifi_is_connected(void) { return s_wifi_connected; }

void hal_wifi_status_str(char *buf, size_t buf_sz)
{
    if (!buf || !buf_sz) return;
    snprintf(buf, buf_sz, "WiFi: %s (SSID:%s)",
             s_wifi_connected ? "ON" : "IDLE",
             s_ssid[0] ? s_ssid : "none");
}

int hal_wifi_http_get(const char *host, const char *path, char *out, size_t out_sz)
{
    if (!host || !host[0] || !out || out_sz < 16) return -1;
    const char *p = (path && path[0]) ? path : "/";
#ifdef ESP_PLATFORM
    if (!ensure_wifi_connected()) {
        return snprintf(out, out_sz, "httpget: Wi-Fi offline (set creds in Diag 'w' or /sd/wifi.cfg)\n");
    }
    struct addrinfo hints = { 0 }, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) {
        return snprintf(out, out_sz, "httpget: DNS failed for %s\n", host);
    }
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) { freeaddrinfo(res); return -1; }
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd); freeaddrinfo(res);
        return snprintf(out, out_sz, "httpget: connect failed\n");
    }
    freeaddrinfo(res);
    char req[160];
    int rlen = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", p, host);
    send(fd, req, (size_t)rlen, 0);
    size_t got = 0;
    while (got + 1 < out_sz) {
        int n = recv(fd, out + got, out_sz - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    out[got] = '\0';
    close(fd);
    return (int)got;
#else
    return snprintf(out, out_sz, "httpget(sim): GET http://%s%s [offline sim]\n", host, p);
#endif
}

/* ============================================================================
 * Wi-Fi Remote Keyboard Bridge (Telnet Server over LwIP, Port 23, Lazy-Init)
 * ============================================================================ */
static volatile bool s_telnet_run = false;
static uint16_t      s_telnet_port = 23;
static char          s_telnet_ip[24] = "0.0.0.0";

#ifdef ESP_PLATFORM
static TaskHandle_t  s_telnet_task = NULL;
static int           s_telnet_listen_fd = -1;

static void telnet_kbd_task(void *arg)
{
    (void)arg;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(s_telnet_port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { s_telnet_run = false; s_telnet_task = NULL; vTaskDelete(NULL); return; }
    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 1) != 0) {
        close(lfd);
        s_telnet_run = false;
        s_telnet_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    setsockopt(lfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    s_telnet_listen_fd = lfd;

    while (s_telnet_run) {
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) continue;
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        const char *hello = "Cardputer ADV Remote Keyboard Bridge ready. Type to send keys!\r\n";
        send(cfd, hello, strlen(hello), 0);

        int iac_skip = 0;
        uint8_t rx[32];
        while (s_telnet_run) {
            int n = recv(cfd, rx, sizeof(rx), 0);
            if (n == 0) break;
            if (n < 0) continue;
            char out[33];
            int olen = 0;
            for (int i = 0; i < n; i++) {
                uint8_t b = rx[i];
                if (iac_skip > 0) { iac_skip--; continue; }
                if (b == 0xFF) { iac_skip = 2; continue; } /* Telnet IAC command */
                if (b == '\r') b = '\n';
                else if (b == '\n' && i > 0 && rx[i - 1] == '\r') continue;
                if (b == 0x7F) b = '\b';
                out[olen++] = (char)b;
            }
            if (olen > 0) {
                out[olen] = '\0';
                hal_kbd_inject_str(out);
            }
        }
        close(cfd);
    }

    close(lfd);
    s_telnet_listen_fd = -1;
    s_telnet_task = NULL;
    vTaskDelete(NULL);
}

bool hal_telnet_start(uint16_t port)
{
    if (s_telnet_run) return true;
    if (!ensure_wifi_connected()) return false;
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif) {
        esp_netif_ip_info_t ip;
        if (esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
            snprintf(s_telnet_ip, sizeof(s_telnet_ip), IPSTR, IP2STR(&ip.ip));
        }
    }
    s_telnet_port = port ? port : 23;
    s_telnet_run = true;
    if (xTaskCreate(telnet_kbd_task, "telnet_kbd", 3072, NULL, 3, &s_telnet_task) != pdPASS) {
        s_telnet_run = false;
        return false;
    }
    return true;
}

void hal_telnet_stop(void)
{
    s_telnet_run = false;
    for (int i = 0; i < 20 && s_telnet_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
#else
bool hal_telnet_start(uint16_t port)
{
    s_telnet_port = port ? port : 23;
    snprintf(s_telnet_ip, sizeof(s_telnet_ip), "127.0.0.1");
    s_telnet_run = true;
    return true;
}
void hal_telnet_stop(void) { s_telnet_run = false; }
#endif

bool hal_telnet_active(void) { return s_telnet_run; }

void hal_telnet_status_str(char *out, size_t out_sz)
{
    if (!out || !out_sz) return;
    if (s_telnet_run) {
        snprintf(out, out_sz, "Telnet KBD: ON (%s:%u)", s_telnet_ip, (unsigned)s_telnet_port);
    } else {
        snprintf(out, out_sz, "Telnet KBD: OFF (Diag 't' to start)");
    }
}

