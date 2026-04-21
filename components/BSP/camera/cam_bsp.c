#include "cam_bsp.h"
#include "esp_log.h"
#include "sensor.h"

static const char *TAG = "CAM_BSP";

// =========================================================
// 摄像头引脚映射配置
// =========================================================
#define CAM_PIN_PWDN    -1
#define CAM_PIN_RESET   -1
#define CAM_PIN_XCLK    -1

#define CAM_PIN_SIOD     4
#define CAM_PIN_SIOC     5
#define CAM_PIN_D7      10
#define CAM_PIN_D6      11
#define CAM_PIN_D5      12
#define CAM_PIN_D4      14
#define CAM_PIN_D3      16
#define CAM_PIN_D2      18
#define CAM_PIN_D1      17
#define CAM_PIN_D0      15
#define CAM_PIN_VSYNC    6
#define CAM_PIN_HREF     7
#define CAM_PIN_PCLK    13

// =========================================================
// 初始化摄像头（上下+左右都矫正 + 超清画质）
// =========================================================
esp_err_t bsp_camera_init(void) {
    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = CAM_PIN_D0;
    config.pin_d1 = CAM_PIN_D1;
    config.pin_d2 = CAM_PIN_D2;
    config.pin_d3 = CAM_PIN_D3;
    config.pin_d4 = CAM_PIN_D4;
    config.pin_d5 = CAM_PIN_D5;
    config.pin_d6 = CAM_PIN_D6;
    config.pin_d7 = CAM_PIN_D7;
    config.pin_xclk = CAM_PIN_XCLK;
    config.pin_pclk = CAM_PIN_PCLK;
    config.pin_vsync = CAM_PIN_VSYNC;
    config.pin_href = CAM_PIN_HREF;
    config.pin_sccb_sda = CAM_PIN_SIOD;
    config.pin_sccb_scl = CAM_PIN_SIOC;
    config.pin_pwdn = CAM_PIN_PWDN;
    config.pin_reset = CAM_PIN_RESET;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;

    config.frame_size = FRAMESIZE_UXGA;
    config.jpeg_quality = 8;
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "初始化失败！错误码: 0x%x", err);
        return err;
    }

    sensor_t *s = esp_camera_sensor_get();

    // ✅ 修复上下颠倒
    s->set_vflip(s, 1);
    // ✅ 修复左右颠倒（新增这行）
    s->set_hmirror(s,0);

    // 画质优化
    s->set_brightness(s, 1);
    s->set_contrast(s, 2);
    s->set_saturation(s, 1);
    s->set_exposure_ctrl(s, 1);
    s->set_gain_ctrl(s, 1);

    ESP_LOGI(TAG, "摄像头初始化成功！画面已完全矫正+超清优化");
    return ESP_OK;
}

camera_fb_t* bsp_camera_take_picture(void) {
    return esp_camera_fb_get(); 
}

void bsp_camera_return_fb(camera_fb_t *fb) {
    if (fb) {
        esp_camera_fb_return(fb); 
    }
}