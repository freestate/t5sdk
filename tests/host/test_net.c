/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/net/net_wifi.c: net_init() bring-up and retries.
 *
 * The fakes count what net_init() creates. The netif fake behaves like ESP-IDF:
 * a second default STA netif is refused (on the device, esp_netif_create_default_wifi_sta()
 * then hits assert(netif) and the chip aborts). Each scenario runs in a forked child,
 * so it starts from net_wifi.c's initial static state.
 */
#include "mini_test.h"

#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_hosted.h"
#include "nvs.h"
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* ---- counters and knobs ------------------------------------------------------ */
static int n_netif_created, n_netif_refused, n_eg_created, n_mutex_created;
static int n_wifi_init_calls, n_wifi_init_ok, n_hosted_init_calls;
static int fail_hosted_init, fail_wifi_init, fail_wifi_start;   /* fail the next N calls */
static bool c6_powered;

/* ---- esp_event / esp_netif ------------------------------------------------------ */
esp_event_base_t const WIFI_EVENT = "WIFI_EVENT";
esp_event_base_t const IP_EVENT = "IP_EVENT";
esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }
esp_err_t esp_event_handler_register(esp_event_base_t b, int32_t id, esp_event_handler_t h, void *a)
{
    (void)b; (void)id; (void)h; (void)a;
    return ESP_OK;
}
esp_err_t esp_netif_init(void) { return ESP_OK; }
static int s_netif_obj;
esp_netif_t *esp_netif_create_default_wifi_sta(void)
{
    if (n_netif_created) {          /* duplicate "WIFI_STA_DEF": IDF returns NULL, then asserts */
        n_netif_refused++;
        return NULL;
    }
    n_netif_created++;
    return (esp_netif_t *)&s_netif_obj;
}
esp_err_t esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *ip)
{
    (void)n;
    memset(ip, 0, sizeof(*ip));
    return ESP_OK;
}

/* ---- esp_wifi ---------------------------------------------------------------------- */
esp_err_t esp_wifi_init(const wifi_init_config_t *c)
{
    (void)c;
    n_wifi_init_calls++;
    if (fail_wifi_init) {
        fail_wifi_init--;
        return ESP_FAIL;
    }
    n_wifi_init_ok++;
    return ESP_OK;
}
esp_err_t esp_wifi_set_storage(wifi_storage_t s) { (void)s; return ESP_OK; }
esp_err_t esp_wifi_set_mode(wifi_mode_t m) { (void)m; return ESP_OK; }
esp_err_t esp_wifi_start(void)
{
    if (fail_wifi_start) {
        fail_wifi_start--;
        return ESP_FAIL;
    }
    return ESP_OK;
}
esp_err_t esp_wifi_connect(void) { return ESP_OK; }
esp_err_t esp_wifi_disconnect(void) { return ESP_OK; }
esp_err_t esp_wifi_set_config(wifi_interface_t i, wifi_config_t *c) { (void)i; (void)c; return ESP_OK; }
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *c, bool b) { (void)c; (void)b; return ESP_OK; }
esp_err_t esp_wifi_scan_stop(void) { return ESP_OK; }
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *n) { *n = 0; return ESP_OK; }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r) { (void)r; *n = 0; return ESP_OK; }
esp_err_t esp_wifi_clear_ap_list(void) { return ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) { memset(ap, 0, sizeof(*ap)); return ESP_FAIL; }

/* ---- esp_hosted ---------------------------------------------------------------------- */
int esp_hosted_init(void)
{
    n_hosted_init_calls++;
    if (fail_hosted_init) {
        fail_hosted_init--;
        return -1;
    }
    return 0;
}
int esp_hosted_connect_to_slave(void) { return 0; }
int esp_hosted_get_coprocessor_fwversion(esp_hosted_coprocessor_fwver_t *v)
{
    v->major1 = 1; v->minor1 = 4; v->patch1 = 1;
    return 0;
}

/* ---- nvs: empty store (no credentials, auto-connect default) ------------------------ */
esp_err_t nvs_open(const char *ns, nvs_open_mode_t m, nvs_handle_t *h) { (void)ns; (void)m; (void)h; return ESP_ERR_NOT_FOUND; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *o, size_t *l) { (void)h; (void)k; (void)o; (void)l; return ESP_ERR_NOT_FOUND; }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; (void)k; (void)v; return ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *o) { (void)h; (void)k; (void)o; return ESP_ERR_NOT_FOUND; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; (void)k; (void)v; return ESP_OK; }
esp_err_t nvs_erase_all(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }

/* ---- board ----------------------------------------------------------------------------- */
bool board_c6_powered(void) { return c6_powered; }
esp_err_t board_c6_power_on(void) { return ESP_OK; }   /* c6_powered stays as the test set it */
bool board_sdmmc_lock(uint32_t timeout_ms) { (void)timeout_ms; return true; }
void board_sdmmc_unlock(void) {}

/* ---- FreeRTOS -------------------------------------------------------------------------- */
struct host_event_group { EventBits_t bits; };
struct host_semaphore { int unused; };
EventGroupHandle_t xEventGroupCreate(void)
{
    n_eg_created++;
    return calloc(1, sizeof(struct host_event_group));
}
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b) { return g->bits |= b; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b) { EventBits_t o = g->bits; g->bits &= ~b; return o; }
EventBits_t xEventGroupGetBits(EventGroupHandle_t g) { return g->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, BaseType_t c, BaseType_t a, TickType_t t)
{
    (void)b; (void)c; (void)a; (void)t;
    return g->bits;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    n_mutex_created++;
    return calloc(1, sizeof(struct host_semaphore));
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }

/* A created task runs synchronously until it deletes itself or first sleeps:
 * enough to drive service_task through its start-up and one loop pass. */
static jmp_buf s_task_exit;
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t depth, void *p, unsigned int prio,
                       TaskHandle_t *h)
{
    (void)name; (void)depth; (void)prio;
    static int handle;
    if (h) *h = (TaskHandle_t)&handle;
    if (!setjmp(s_task_exit)) {
        fn(p);
    }
    return pdPASS;
}
void vTaskDelete(TaskHandle_t t) { (void)t; longjmp(s_task_exit, 1); }
void vTaskDelay(TickType_t t) { (void)t; longjmp(s_task_exit, 1); }

#include "../../components/net/net_wifi.c"

/* ---- events seen by the app ------------------------------------------------------------ */
static int n_link_up, n_link_fail;
static void on_net_event(net_event_t ev, esp_err_t err)
{
    (void)err;
    if (ev == NET_EV_LINK_UP) n_link_up++;
    if (ev == NET_EV_LINK_FAIL) n_link_fail++;
}

/* ---- scenarios ---------------------------------------------------------------------------- */

/* the documented "C6 not powered" error leaves nothing behind */
static void test_no_power_creates_nothing(void)
{
    c6_powered = false;
    TEST_EQ(net_init(0), ESP_ERR_INVALID_STATE);
    TEST_FALSE(net_ready());
    TEST_EQ(n_netif_created, 0);
    TEST_EQ(n_eg_created, 0);
    TEST_EQ(n_mutex_created, 0);
}

/* F3-1: error first, then the retry the API invites */
static void test_retry_after_no_power(void)
{
    c6_powered = false;
    TEST_EQ(net_init(0), ESP_ERR_INVALID_STATE);
    c6_powered = true;
    TEST_EQ(net_init(0), ESP_OK);
    TEST_TRUE(net_ready());
    TEST_EQ(n_netif_created, 1);
    TEST_EQ(n_netif_refused, 0);     /* on the device: no assert(netif) abort */
    TEST_EQ(n_eg_created, 1);
    TEST_EQ(n_mutex_created, 1);
}

/* a failure at each later stage, then retries: every object is created once,
 * esp_wifi_init runs again only until it has succeeded */
static void test_retry_after_each_stage(void)
{
    c6_powered = true;
    fail_hosted_init = 1;
    TEST_NE(net_init(0), ESP_OK);
    fail_wifi_init = 1;
    TEST_NE(net_init(0), ESP_OK);
    fail_wifi_start = 1;
    TEST_NE(net_init(0), ESP_OK);
    TEST_EQ(net_init(0), ESP_OK);
    TEST_TRUE(net_ready());
    TEST_EQ(n_netif_created, 1);
    TEST_EQ(n_netif_refused, 0);
    TEST_EQ(n_eg_created, 1);
    TEST_EQ(n_mutex_created, 1);
    TEST_EQ(n_wifi_init_ok, 1);
    TEST_EQ(n_wifi_init_calls, 2);   /* the failed one + the one that succeeded, not again after */

    /* once up, net_init is a no-op */
    const int hosted = n_hosted_init_calls, wifi = n_wifi_init_calls;
    TEST_EQ(net_init(0), ESP_OK);
    TEST_EQ(n_hosted_init_calls, hosted);
    TEST_EQ(n_wifi_init_calls, wifi);
}

/* the field path: the service reports LINK_FAIL, the app starts it again */
static void test_service_restart_after_link_fail(void)
{
    net_set_callback(on_net_event);
    c6_powered = false;              /* power-on "succeeds" but the rail is not up yet */
    TEST_EQ(net_service_start(), ESP_OK);
    TEST_EQ(n_link_fail, 1);
    TEST_EQ(net_state(), NET_LINK_FAILED);
    c6_powered = true;
    TEST_EQ(net_service_start(), ESP_OK);
    TEST_EQ(n_link_up, 1);
    TEST_TRUE(net_ready());
    TEST_EQ(n_netif_created, 1);
    TEST_EQ(n_netif_refused, 0);
    TEST_EQ(n_eg_created, 1);
    TEST_EQ(n_mutex_created, 1);
}

/* run one scenario in a child process with fresh static state; the child sends its
 * pass/fail counts back through a pipe */
static void run_isolated(const char *name, void (*fn)(void))
{
    int fd[2];
    if (pipe(fd) != 0) {
        perror("pipe");
        exit(2);
    }
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        g_pass = g_fail = 0;
        fn();
        int r[2] = { g_pass, g_fail };
        if (write(fd[1], r, sizeof(r)) != (ssize_t)sizeof(r)) _exit(3);
        _exit(0);
    }
    close(fd[1]);
    int r[2] = { 0, 1 };             /* a crashed child counts as one failure */
    ssize_t got = read(fd[0], r, sizeof(r));
    close(fd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (got != (ssize_t)sizeof(r) || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("  FAIL %s: child did not finish (status %d)\n", name, status);
        r[0] = 0;
        r[1] = 1;
    }
    g_pass += r[0];
    g_fail += r[1];
}

int main(void)
{
    SUITE("test_net");
    run_isolated("no power creates nothing", test_no_power_creates_nothing);
    run_isolated("retry after no power", test_retry_after_no_power);
    run_isolated("retry after each stage", test_retry_after_each_stage);
    run_isolated("service restart after LINK_FAIL", test_service_restart_after_link_fail);
    TALLY("test_net");
}
