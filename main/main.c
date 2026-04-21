#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"

// 引入我们的底层驱动库
#include "cam_bsp.h"
#include "ble_bsp.h"
#include "sd_bsp.h"
static const char *TAG = "APP_MAIN";

// =========================================================
// 全局硬件/系统资源初始化
// =========================================================
static void system_base_init(void) {
    // 初始化 NVS (蓝牙配对、WiFi 密码存储都需要用到它)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

void app_main(void) {
    ESP_LOGI(TAG, "===========================================");
    ESP_LOGI(TAG, "    ESP32-S3 智能相机中控系统 启动！       ");
    ESP_LOGI(TAG, "===========================================");

    // 1. 初始化基础系统
    system_base_init();
    //初始化sd卡
    if (bsp_sd_init() != ESP_OK) {
        ESP_LOGW(TAG, "警告：SD卡未就绪，照片将无法保存！");
    }
    ESP_LOGI(TAG, "等待供电平稳...");
    vTaskDelay(500); // 延时 0.5 秒
    // 2. 初始化摄像头模块
    if (bsp_camera_init() != ESP_OK) {
        ESP_LOGE(TAG, "系统由于摄像头异常，暂停后续初始化！");
        return; // 保护机制：如果摄像头没接好，就不往下走了
    }

    // 3. 启动低功耗蓝牙 (BLE) 监听
    bsp_ble_init();

    ESP_LOGI(TAG, "=> 所有模块加载完毕，系统进入待机状态，等待手机指令...");
}