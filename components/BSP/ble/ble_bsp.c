/**
 * @file ble_bsp.c
 * @brief BLE 低功耗蓝牙底层服务模块 (基于 NimBLE 协议栈)
 * 
 * @note 架构设计原则：
 * 1. **异步非阻塞**：蓝牙回调运行在底层协议栈任务中，严禁执行耗时操作（如拍照、SD卡写入）。
 * 2. **任务解耦**：所有高耗时业务逻辑均通过 FreeRTOS 任务通知 (Task Notification) 委派给主循环处理。
 * 3. **自动重连**：实现了断开连接后自动重启广播的逻辑，确保设备始终可被发现。
 */

 #include <stdio.h>
 #include <string.h>
 #include "esp_log.h"
 #include "freertos/FreeRTOS.h"
 #include "freertos/task.h"
 
 // --- NimBLE 蓝牙协议栈核心库 ---
 #include "esp_nimble_hci.h"        // ESP32 控制器与主机之间的 HCI 接口
 #include "nimble/nimble_port.h"    // NimBLE 端口抽象层
 #include "nimble/nimble_port_freertos.h" // FreeRTOS 适配层
 #include "host/ble_hs.h"           // 蓝牙主机栈核心配置
 #include "services/gap/ble_svc_gap.h"   // GAP (通用访问配置文件) 服务：负责广播、连接
 #include "services/gatt/ble_svc_gatt.h" // GATT (通用属性配置文件) 服务：负责数据传输
 
 #include "ble_bsp.h"
 
 static const char *TAG = "BLE_BSP";
 static void ble_app_advertise(void); // 内部广播前置声明
 
 // 【核心架构桥梁】：引入外部在 main.c 中创建的主业务任务句柄
 // 用于将蓝牙接收到的指令“跨任务”发送给摄像头主控逻辑
 extern TaskHandle_t xCameraTaskHandle; 
 
 // =========================================================
 // 1. GATT 特征值读写回调 (处理手机指令的核心入口)
 // =========================================================
 /**
  * @brief GATT 属性访问回调函数
  * @param conn_handle 连接句柄
  * @param attr_handle 属性句柄
  * @param ctxt 访问上下文（包含操作类型、数据缓冲区等）
  * @param arg 用户自定义参数
  * @return 0 表示成功，非 0 表示错误
  */
 static int gatt_svr_chr_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg) {
     
     // --- 【读操作】手机请求读取当前状态 ---
     if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
         const char *msg = "ESP32-S3 Edge AI Ready!";
         // 将状态字符串追加到 outgoing message buffer (om) 中发送给手机
         os_mbuf_append(ctxt->om, msg, strlen(msg));
         ESP_LOGI(TAG, "=> 已向手机发送设备状态: %s", msg);
         return 0;
     }
 
     // --- 【写操作】手机下发控制指令 ---
     if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
         char buf[128] = {0};
         uint16_t len = OS_MBUF_PKTLEN(ctxt->om); // 获取接收到的数据包长度
 
         // 安全提取字符串指令，防止内存越界或非法字符
         if (len > 0 && len < (sizeof(buf) - 1)) {
             os_mbuf_copydata(ctxt->om, 0, len, buf);
             buf[len] = '\0'; // 确保字符串以 null 结尾
             ESP_LOGW(TAG, "=> 收到远端指令: [%s]", buf);
 
             // ---------------------------------------------------------
             // 指令路由分发中心 (Command Router)
             // ---------------------------------------------------------
             if (strcmp(buf, "take_photo") == 0) {
                 // 【架构级优化】：绝不在此处阻塞！仅向主任务发送唤醒信号。
                 // xTaskNotifyGive 是 FreeRTOS 中最高效的任务间通信方式之一
                 if (xCameraTaskHandle != NULL) {
                     xTaskNotifyGive(xCameraTaskHandle); 
                     ESP_LOGI(TAG, "=> 已唤醒主业务线程，蓝牙回调极速退出");
                 } else {
                     ESP_LOGE(TAG, "❌ 业务任务未创建，信号丢失！");
                 }
             } 
             // 未来可以在此增加更多指令，例如 "start_ai", "stop_ai"
             else {
                 ESP_LOGW(TAG, "未知的指令内容: %s", buf);
             }
         } else {
             ESP_LOGW(TAG, "指令长度异常: %d", len);
         }
         return 0;
     }
     return 0;
 }
 
 // =========================================================
 // 2. GATT 服务表配置 (UUID 定义与服务注册)
 // =========================================================
 /**
  * @brief GATT 服务定义数组
  * @note UUID 说明：
  * - 0xAAAA: 自定义主服务 UUID，手机端扫描时需匹配此 ID
  * - 0x1111: 自定义特征值 UUID，手机端读写数据的目标地址
  */
 static const struct ble_gatt_svc_def gatt_svcs[] = {
     {
         .type = BLE_GATT_SVC_TYPE_PRIMARY, // 定义为主服务
         .uuid = BLE_UUID16_DECLARE(0xAAAA), // 主服务 UUID
         .characteristics = (struct ble_gatt_chr_def[]) {
             {
                 .uuid = BLE_UUID16_DECLARE(0x1111), // 读写特征值 UUID
                 .access_cb = gatt_svr_chr_access,   // 绑定上面写好的回调函数
                 // 权限标志：同时支持读取 (READ) 和写入 (WRITE)，且支持不带响应的写入 (WRITE_NO_RSP) 可选
                 .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE, 
             },
             { 0 } // 特征值数组结束符 (NimBLE 要求必须以全 0 结构体结尾)
         },
     },
     { 0 } // 服务数组结束符
 };
 
 // =========================================================
 // 3. GAP 连接与断开事件回调 (链路层管理)
 // =========================================================
 /**
  * @brief GAP 事件处理函数
  * @note 负责处理连接建立、断开、广播超时等底层链路事件
  */
 static int ble_gap_event(struct ble_gap_event *event, void *arg) {
     switch (event->type) {
         case BLE_GAP_EVENT_CONNECT:
             // 尝试连接的结果回调
             if (event->connect.status == 0) {
                 ESP_LOGI(TAG, "🔗 成功与手机建立连接！");
             } else { 
                 // 连接失败（可能是超时或被拒绝），重新开启广播以便其他设备连接
                 ESP_LOGE(TAG, "连接失败 (status=%d)，重启广播...", event->connect.status); 
                 ble_app_advertise(); 
             }
             break;
             
         case BLE_GAP_EVENT_DISCONNECT:
             // 连接断开回调（正常断开或意外丢失信号）
             ESP_LOGI(TAG, "💔 手机已断开连接 (reason=0x%02x)！重新开启广播...", event->disconnect.reason);
             ble_app_advertise(); // 断开后必须重新广播，否则设备会“隐身”
             break;
             
         default:
             break;
     }
     return 0;
 }
 
 // =========================================================
 // 4. 配置并启动蓝牙广播 (Advertisement)
 // =========================================================
 /**
  * @brief 启动 BLE 广播
  * @note 广播是 BLE 设备被手机发现的唯一途径
  */
 static void ble_app_advertise(void) {
     struct ble_gap_adv_params adv_params;
     struct ble_hs_adv_fields fields;
 
     // --- 配置广播数据体 (Advertising Data) ---
     memset(&fields, 0, sizeof fields);
     fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP; // 一般可发现模式，不支持经典蓝牙
     fields.name = (uint8_t *)ble_svc_gap_device_name(); // 获取在 GAP 服务中设置的设备名称
     fields.name_len = strlen((char *)fields.name);
     fields.name_is_complete = 1; // 标记名称是完整的
     
     // 将配置好的字段应用到广播包中
     ble_gap_adv_set_fields(&fields);
 
     // --- 配置广播行为模式 ---
     memset(&adv_params, 0, sizeof adv_params);
     adv_params.conn_mode = BLE_GAP_CONN_MODE_UND; // 不可定向连接模式（允许任何设备连接）
     adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN; // 一般可发现模式
 
     // 正式启动广播
     // BLE_HS_FOREVER: 广播直到有设备连接或手动停止
     ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                       &adv_params, ble_gap_event, NULL);
     ESP_LOGI(TAG, "📡 BLE 广播已启动 (名称: %s)", fields.name);
 }
 
 // =========================================================
 // 5. 协议栈同步回调及主循环守护任务
 // =========================================================
 /**
  * @brief 蓝牙主机栈同步回调
  * @note 当 NimBLE 协议栈完成初始化并与 Controller (HCI) 同步后调用
  */
 static void ble_on_sync(void) {
     ESP_LOGI(TAG, "BLE 协议栈已与控制器同步");
     ble_app_advertise(); // 协议栈准备好后，立刻开始广播
 }
 
 /**
  * @brief BLE 主机任务入口函数
  * @note 此任务由 NimBLE 内部创建，通常运行在 Core 0，负责处理所有蓝牙协议栈事件
  */
 static void ble_host_task(void *param) {
     ESP_LOGI(TAG, "BLE 协议栈底层守护循环已启动");
     nimble_port_run(); // 阻塞运行 NimBLE 栈的事件循环
     // 如果 run 返回，说明协议栈退出了，进行清理
     nimble_port_freertos_deinit();
 }
 
 // =========================================================
 // 6. 暴露给 main 的初始化接口
 // =========================================================
 void bsp_ble_init(void) {
     ESP_LOGI(TAG, "正在初始化 NimBLE 协议栈...");
     
     // 1. 初始化 NimBLE 端口层 (内存池、事件队列等)
     nimble_port_init();
     
     // 2. 设置设备在手机上显示的名称 (最大 31 字节)
     ble_svc_gap_device_name_set("ESP32-S3-EDGE-AI"); 
     
     // 3. 注册 GATT 读写服务
     // 计算服务所需的属性数量并注册服务定义
     ble_gatts_count_cfg(gatt_svcs); 
     ble_gatts_add_svcs(gatt_svcs);  
 
     // 4. 注册同步回调：当底层 HCI 准备好时触发 ble_on_sync
     ble_hs_cfg.sync_cb = ble_on_sync;
     
     // 5. 创建 FreeRTOS 任务运行协议栈
     // 此任务将一直运行，处理蓝牙收发包、加密、连接管理等底层逻辑
     nimble_port_freertos_init(ble_host_task);
     
     ESP_LOGI(TAG, "BLE 初始化完成，等待协议栈同步...");
 }