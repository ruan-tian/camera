#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// 引入我们的底层驱动库
#include "cam_bsp.h"
#include "ble_bsp.h"
#include "sd_bsp.h"

static const char *TAG = "APP_MAIN";

// 【核心架构跃迁 1】：定义一个全局的任务句柄
// 它就像一个对讲机，蓝牙模块通过它呼叫主循环任务
TaskHandle_t xCameraTaskHandle = NULL;

// =========================================================
// 基础系统初始化 (NVS 存储是蓝牙配对所必须的)
// =========================================================
static void system_base_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

// =========================================================
// 【核心架构跃迁 2】：独立的业务处理线程 (未来的 AI 大脑)
// 这个函数是一个死循环，但平时它在“睡觉”，不消耗任何 CPU 算力
// =========================================================
void camera_process_task(void *pvParameters) {
    while(1) {
        // 1. 任务阻塞在这里死等。只有收到“任务通知(打响指)”，它才会醒来往下走
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        // 2. 被唤醒后，开始干脏活累活！(此时蓝牙早就回去继续监听了，完全不卡顿)
        ESP_LOGI(TAG, ">>> 接收到蓝牙触发信号，主任务苏醒，开始工作... <<<");
        
        // 调用摄像头驱动拍照
        camera_fb_t *fb = bsp_camera_take_picture();
        if (fb) {
            ESP_LOGI(TAG, "✅ 拍照成功！图片大小: %zu 字节, 分辨率: %dx%d", fb->len, fb->width, fb->height);
            
            // -----------------------------------------------------
            // 【预留的黄金位置】：未来在这里插入 AI 图像识别代码！
            // 比如: ai_detect_face(fb->buf);
            // -----------------------------------------------------

            // 存入物理磁盘 (这个动作极慢，但放在这里完全不怕卡死)
            bsp_sd_save_picture(fb);
            
            // 【生命线】：无论发生什么，用完必须归还内存，否则拍两次就内存溢出死机！
            bsp_camera_return_fb(fb);
            
            ESP_LOGI(TAG, "=> 照片处理完毕，主任务重新进入休眠待机。\n");
        } else {
            ESP_LOGE(TAG, "❌ 拍照失败！");
        }
    }
}

// =========================================================
// 程序的真正起点
// =========================================================
void app_main(void) {
    ESP_LOGI(TAG, "===========================================");
    ESP_LOGI(TAG, "    ESP32-S3 智能边缘 AI 节点 启动！       ");
    ESP_LOGI(TAG, "===========================================");

    // 1. 初始化系统底层
    system_base_init();

    // 2. 挂载 SD 卡
    if (bsp_sd_init() != ESP_OK) {
        ESP_LOGW(TAG, "警告：SD卡未就绪，照片将无法保存！");
    }

    // 3. 延时 500ms，等刚才 SD 卡拉低的电压平稳下来
    ESP_LOGI(TAG, "等待供电平稳...");
    vTaskDelay(pdMS_TO_TICKS(500)); 

    // 4. 初始化摄像头
    if (bsp_camera_init() != ESP_OK) {
        ESP_LOGE(TAG, "系统由于摄像头异常，暂停后续初始化！");
        return; // 硬件坏了就直接停机保护
    }

    // 5. 初始化并启动蓝牙广播
    bsp_ble_init();

    // =========================================================================
    // 【核心架构跃迁 3】：创建独立任务，并把它死死绑定在 Core 1 (核心 1) 上！
    // ESP32-S3 有两个核心。系统底层和蓝牙跑在 Core 0。
    // 我们把耗时的拍照、写卡、以及未来的 AI 模型，全部扔给空闲的 Core 1。
    // 这样两个大脑互不干扰，性能榨干！
    // =========================================================================
    xTaskCreatePinnedToCore(
        camera_process_task,   // 任务函数名
        "cam_task",            // 任务代号
        1024 * 8,              // 分配 8KB 的独立堆栈内存 (如果将来跑大 AI 模型，这里要改大)
        NULL,                  // 传参 (不需要)
        5,                     // 优先级 (中等优先级)
        &xCameraTaskHandle,    // 绑定的句柄 (对讲机)
        1                      // 强制绑定到 CPU 核心 1
    );

    ESP_LOGI(TAG, "=> 所有模块加载完毕，系统双核协同运作中...");
}