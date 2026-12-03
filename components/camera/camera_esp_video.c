/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Camera backend: Espressif esp_video + esp_cam_sensor (as in the Tab5 BSP v1.3.4).
 * SC202CS on MIPI-CSI (1-lane RAW8 1280x720 30 fps) -> P4 ISP -> RGB565,
 * V4L2-style API on /dev/video0. The sensor shares our internal I2C bus.
 */
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include "camera.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "linux/videodev2.h"
#include "esp_video_init.h"
#include "esp_video_device.h"
#include "esp_video_ioctl.h"
#include "esp_video_isp_ioctl.h"
#include "esp_cam_sensor.h"
#include "esp_cam_sensor_xclk.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "camera";

#define NBUF 2

static bool s_inited;
static int s_fd = -1;
static uint8_t *s_buf[NBUF];
static bool s_streaming;
static char s_sensor[24] = "-";
static uint16_t s_pid;
static int s_isp_fd = -1;
static float s_wb_r = CONFIG_CAMERA_WB_RED_X1000 / 1000.0f;
static float s_wb_b = CONFIG_CAMERA_WB_BLUE_X1000 / 1000.0f;
static bool s_wb_cal;
static int s_dq_timeout_ms;      /* current VIDIOC_S_DQBUF_TIMEOUT */

static esp_err_t wb_apply(void)
{
    if (s_isp_fd < 0) {
        return ESP_ERR_INVALID_STATE;
    }
    struct v4l2_ext_control c[2] = {
        { .id = V4L2_CID_RED_BALANCE,  .value = (int32_t)(s_wb_r * V4L2_CID_RED_BALANCE_DEN) },
        { .id = V4L2_CID_BLUE_BALANCE, .value = (int32_t)(s_wb_b * V4L2_CID_BLUE_BALANCE_DEN) },
    };
    struct v4l2_ext_controls cs = { .ctrl_class = V4L2_CTRL_CLASS_USER, .count = 2, .controls = c };
    return ioctl(s_isp_fd, VIDIOC_S_EXT_CTRLS, &cs) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t camera_set_white_balance(float r, float b)
{
    s_wb_r = r < 0.25f ? 0.25f : r > 3.99f ? 3.99f : r;
    s_wb_b = b < 0.25f ? 0.25f : b > 3.99f ? 3.99f : b;
    return wb_apply();
}

void camera_get_white_balance(float *r, float *b)
{
    *r = s_wb_r;
    *b = s_wb_b;
}

bool camera_white_balance_calibrated(void)
{
    return s_wb_cal;
}

esp_err_t camera_save_white_balance(void)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open("camera", NVS_READWRITE, &h), TAG, "nvs open");
    nvs_set_u32(h, "wb_r", (uint32_t)(s_wb_r * 1000));
    nvs_set_u32(h, "wb_b", (uint32_t)(s_wb_b * 1000));
    esp_err_t e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) {
        s_wb_cal = true;
    }
    return e;
}

static void wb_load(void)
{
    nvs_handle_t h;
    uint32_t r, b;
    if (nvs_open("camera", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u32(h, "wb_r", &r) == ESP_OK && nvs_get_u32(h, "wb_b", &b) == ESP_OK) {
            s_wb_r = r / 1000.0f;
            s_wb_b = b / 1000.0f;
            s_wb_cal = true;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "white balance R %.3f B %.3f (%s)", s_wb_r, s_wb_b, s_wb_cal ? "calibrated" : "defaults");
}

const char *camera_backend_name(void) { return "esp_video 2.6"; }
const char *camera_sensor_name(void) { return s_sensor; }
uint16_t camera_chip_id(void) { return s_pid; }

esp_err_t camera_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }
#if CONFIG_CAMERA_XCLK_GPIO >= 0 && CONFIG_CAMERA_XCLK_USE_ESP_CLOCK_ROUTER
    /* 24 MHz sensor input clock (the SC202CS register tables assume 24 MHz) */
    static esp_cam_sensor_xclk_handle_t xclk;
    esp_cam_sensor_xclk_config_t xc = {
        .esp_clock_router_cfg = { .xclk_pin = CONFIG_CAMERA_XCLK_GPIO, .xclk_freq_hz = 24000000 },
    };
    if (esp_cam_sensor_xclk_allocate(ESP_CAM_SENSOR_XCLK_ESP_CLOCK_ROUTER, &xclk) == ESP_OK &&
        esp_cam_sensor_xclk_start(xclk, &xc) == ESP_OK) {
        ESP_LOGI(TAG, "XCLK 24 MHz on G%d", CONFIG_CAMERA_XCLK_GPIO);
    } else {
        ESP_LOGW(TAG, "XCLK on G%d failed", CONFIG_CAMERA_XCLK_GPIO);
    }
#endif
    /* CAM_RST (E1.P6) high = sensor out of reset (BSP: feature CAMERA on, wait 100 ms) */
    ESP_RETURN_ON_ERROR(board_reset_line(BOARD_RST_CAM, false), TAG, "CAM_RST");
    vTaskDelay(pdMS_TO_TICKS(100));

    static const esp_video_init_csi_config_t csi = {
        .sccb_config = { .init_sccb = false, .freq = 400000 },
        .reset_pin = -1,
        .pwdn_pin = -1,
    };
    esp_video_init_csi_config_t c = csi;
    c.sccb_config.i2c_handle = board_i2c_bus();
    esp_video_init_config_t cfg = { .csi = &c };
    ESP_RETURN_ON_ERROR(esp_video_init(&cfg), TAG, "esp_video_init (sensor not detected?)");

    s_fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
    ESP_RETURN_ON_FALSE(s_fd >= 0, ESP_FAIL, TAG, "open %s", ESP_VIDEO_MIPI_CSI_DEVICE_NAME);

    struct v4l2_capability cap = {0};
    if (ioctl(s_fd, VIDIOC_QUERYCAP, &cap) == 0) {
        strlcpy(s_sensor, (const char *)cap.card, sizeof(s_sensor));
    }
    esp_cam_sensor_id_t id = {0};
    struct v4l2_ext_control ctl = { .id = ESP_CAM_SENSOR_IOC_G_CHIP_ID, .p_u8 = (uint8_t *)&id, .size = sizeof(id) };
    struct v4l2_ext_controls ctls = { .ctrl_class = V4L2_CTRL_CLASS_ESP_CAM_IOCTL, .count = 1, .controls = &ctl };
    if (ioctl(s_fd, VIDIOC_G_EXT_CTRLS, &ctls) == 0) {
        s_pid = id.pid;
    }
    if (s_pid == 0xEB52) {
        strlcpy(s_sensor, "SC202CS", sizeof(s_sensor));   /* VIDIOC_QUERYCAP only names the bus */
    }
    /* never block forever on a frame: matches POST's "no stall" rule */
    struct timeval to = { .tv_sec = 1, .tv_usec = 0 };
    if (ioctl(s_fd, VIDIOC_S_DQBUF_TIMEOUT, &to) == 0) {
        s_dq_timeout_ms = 1000;
    }

    s_isp_fd = open(ESP_VIDEO_ISP1_DEVICE_NAME, O_RDWR);
    if (s_isp_fd < 0) {
        ESP_LOGW(TAG, "ISP device %s not available: no manual white balance", ESP_VIDEO_ISP1_DEVICE_NAME);
    }
    wb_load();
    ESP_LOGI(TAG, "camera up: %s, PID 0x%04X", s_sensor, s_pid);
    s_inited = true;
    return ESP_OK;
}

esp_err_t camera_start(void)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    if (s_streaming) {
        return ESP_OK;
    }
    struct v4l2_format fmt = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix.width = CONFIG_CAMERA_WIDTH,
        .fmt.pix.height = CONFIG_CAMERA_HEIGHT,
        .fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565,
    };
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_S_FMT, &fmt) == 0, ESP_FAIL, TAG, "S_FMT RGB565 %dx%d",
                        CONFIG_CAMERA_WIDTH, CONFIG_CAMERA_HEIGHT);

    static bool mapped;
    if (!mapped) {
        struct v4l2_requestbuffers req = { .count = NBUF, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
        ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_REQBUFS, &req) == 0, ESP_FAIL, TAG, "REQBUFS");
        for (int i = 0; i < NBUF; i++) {
            struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP, .index = i };
            ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_QUERYBUF, &b) == 0, ESP_FAIL, TAG, "QUERYBUF");
            void *m = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, s_fd, b.m.offset);
            ESP_RETURN_ON_FALSE(m != MAP_FAILED && m, ESP_FAIL, TAG, "mmap");
            s_buf[i] = m;
        }
        mapped = true;
    }
    for (int i = 0; i < NBUF; i++) {
        struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP, .index = i };
        ioctl(s_fd, VIDIOC_QBUF, &b);
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ESP_RETURN_ON_FALSE(ioctl(s_fd, VIDIOC_STREAMON, &type) == 0, ESP_FAIL, TAG, "STREAMON");
    s_streaming = true;
    if (wb_apply() != ESP_OK) {
        ESP_LOGW(TAG, "white balance not applied");
    }
    return ESP_OK;
}

esp_err_t camera_grab(camera_frame_t *f, int timeout_ms)
{
    ESP_RETURN_ON_FALSE(s_streaming, ESP_ERR_INVALID_STATE, TAG, "not streaming");
    if (timeout_ms <= 0) {
        timeout_ms = 1;
    }
    if (timeout_ms != s_dq_timeout_ms) {      /* DQBUF never blocks longer than this */
        struct timeval to = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
        if (ioctl(s_fd, VIDIOC_S_DQBUF_TIMEOUT, &to) == 0) {
            s_dq_timeout_ms = timeout_ms;
        }
    }
    struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
    if (ioctl(s_fd, VIDIOC_DQBUF, &b) != 0) {
        return ESP_ERR_TIMEOUT;
    }
    f->index = b.index;
    f->pixels = (const uint16_t *)s_buf[b.index];
    f->width = CONFIG_CAMERA_WIDTH;
    f->height = CONFIG_CAMERA_HEIGHT;
    if (!(b.flags & V4L2_BUF_FLAG_DONE)) {
        camera_release(f);
        return ESP_ERR_INVALID_RESPONSE;   /* errored frame, skip */
    }
    return ESP_OK;
}

void camera_release(const camera_frame_t *f)
{
    struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP, .index = f->index };
    ioctl(s_fd, VIDIOC_QBUF, &b);
}

esp_err_t camera_stop(void)
{
    if (!s_streaming) {
        return ESP_OK;
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(s_fd, VIDIOC_STREAMOFF, &type);
    s_streaming = false;
    return ESP_OK;
}
