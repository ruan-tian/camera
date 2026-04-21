#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// 引入 NimBLE 核心库
#include "esp_nimble_hci.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

// 包含我们自己写的摄像头头文件，用于跨模块调用
#include "cam_bsp.h" 
#include "ble_bsp.h"
#include "sd_bsp.h"
static const char *TAG = "BLE_BSP";
static void ble_app_advertise(void); // 前置声明

// =========================================================
// 1. 特征值读写回调 (处理手机指令的核心)
// =========================================================
static int gatt_svr_chr_access(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg) {
    
    // 【读操作】手机请求读取数据
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        const char *msg = "ESP32-S3 Cam Ready!";
        os_mbuf_append(ctxt->om, msg, strlen(msg));
        ESP_LOGI(TAG, "=> 回复手机: %s", msg);
        return 0;
    }

    // 【写操作】手机发送指令过来
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        char buf[128] = {0};
        uint16_t len = OS_MBUF_PKTLEN(ctxt->om);

        // 安全拷贝数据并加上字符串结束符，防止越界死机
        if (len > 0 && len < (sizeof(buf) - 1)) {
            os_mbuf_copydata(ctxt->om, 0, len, buf);
            buf[len] = '\0';
            ESP_LOGW(TAG, "=> 收到手机指令: [%s]", buf);

            // ---- 梦幻联动：如果收到 take_photo 指令 ----
            if (strcmp(buf, "take_photo") == 0) {
                ESP_LOGI(TAG, ">>> 正在驱动摄像头拍照... <<<");
                vTaskDelay(pdMS_TO_TICKS(1));
                // 跨模块调用摄像头的接口！
                camera_fb_t *fb = bsp_camera_take_picture();
                if (fb) {
                    ESP_LOGI(TAG, "✅ 拍照成功！图片大小: %zu 字节, 宽: %d, 高: %d", 
                             fb->len, fb->width, fb->height);
                    
                    // 【未来拓展点】：这里可以调用 sd_bsp 把 fb->buf 存入 TF 卡！
                    bsp_sd_save_picture(fb);
                    // 务必归还内存！
                    bsp_camera_return_fb(fb);
                } else {
                    ESP_LOGE(TAG, "❌ 拍照失败！");
                }
            }
        }
        return 0;
    }
    return 0;
}

// =========================================================
// 2. GATT 服务表 (装配 0xAAAA 抽屉和 0x1111 便签)
// =========================================================
static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0xAAAA), 
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(0x1111),
                .access_cb = gatt_svr_chr_access,   
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE, 
            },
            { 0 }
        },
    },
    { 0 }
};

// =========================================================
// 3. GAP 连接与断开事件回调
// =========================================================
static int ble_gap_event(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) ESP_LOGI(TAG, "成功与手机建立连接！");
            else { ESP_LOGE(TAG, "连接失败！"); ble_app_advertise(); }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "手机已断开连接！重新开启广播...");
            ble_app_advertise(); // 断开后必须重新广播！
            break;
    }
    return 0;
}

// =========================================================
// 4. 配置并启动蓝牙广播
// =========================================================
static void ble_app_advertise(void) {
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;

    memset(&fields, 0, sizeof fields);
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)ble_svc_gap_device_name();
    fields.name_len = strlen((char *)fields.name);
    fields.name_is_complete = 1;
    ble_gap_adv_set_fields(&fields);

    memset(&adv_params, 0, sizeof adv_params);
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                      &adv_params, ble_gap_event, NULL);
    ESP_LOGI(TAG, "BLE 广播已启动 (名称: %s)", fields.name);
}

// =========================================================
// 5. 协议栈同步回调及主循环任务
// =========================================================
static void ble_on_sync(void) {
    ble_app_advertise();
}

static void ble_host_task(void *param) {
    ESP_LOGI(TAG, "BLE 协议栈底层循环已启动");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// =========================================================
// 6. 对外暴露的初始化接口
// =========================================================
void bsp_ble_init(void) {
    nimble_port_init();
    ble_svc_gap_device_name_set("ESP32-S3-WIFI-CAM"); // 设置你的设备名
    
    // 注册 GATT 服务 (装入抽屉)
    ble_gatts_count_cfg(gatt_svcs); 
    ble_gatts_add_svcs(gatt_svcs);  

    ble_hs_cfg.sync_cb = ble_on_sync;
    nimble_port_freertos_init(ble_host_task);
}