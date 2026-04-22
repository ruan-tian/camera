/**
 * @file sd_bsp.c
 * @brief SD 卡 (SPI 模式) 底层驱动与文件系统挂载模块
 * @note 针对 74HC125 电平转换模块进行了极限求稳优化 (上拉电阻 + 5MHz降频)
 */

 #include "sd_bsp.h"
 #include "esp_log.h"
 #include "esp_vfs_fat.h"
 #include "sdmmc_cmd.h"
 #include "driver/spi_master.h"
 #include "driver/gpio.h"
 #include <string.h>
 #include <unistd.h> // 提供 fileno() 和 fsync()，用于底层硬件落盘
 
 static const char *TAG = "SD_BSP";
 
 // =========================================================
 // 硬件引脚配置 (黄金安全引脚，避开 PSRAM、JTAG 和 摄像头)
 // =========================================================
 #define PIN_NUM_MOSI  1
 #define PIN_NUM_MISO  2
 #define PIN_NUM_CLK   8
 #define PIN_NUM_CS    9
 
 
 #define MOUNT_POINT "/sdcard"
 
 // 全局的 SD 卡结构体指针
 static sdmmc_card_t *card;
 
 // =========================================================
 // 1. 初始化并挂载 SD 卡
 // =========================================================
 esp_err_t bsp_sd_init(void) {
     esp_err_t ret;
     
     // 配置文件系统挂载参数
     esp_vfs_fat_sdmmc_mount_config_t mount_config = {
         .format_if_mount_failed = false, // 挂载失败不自动格式化，保护数据
         .max_files = 5,                  // 允许最多同时打开 5 个文件
         .allocation_unit_size = 16 * 1024
     };
 
     ESP_LOGI(TAG, "正在初始化 SPI 总线...");
 
     // 【绝杀优化 1：强行开启引脚内部上拉】
     // 解决 74HC125 模块导致的 MISO 信号悬空漂移问题
     gpio_set_pull_mode(PIN_NUM_MOSI, GPIO_PULLUP_ONLY);
     gpio_set_pull_mode(PIN_NUM_MISO, GPIO_PULLUP_ONLY);
     gpio_set_pull_mode(PIN_NUM_CLK,  GPIO_PULLUP_ONLY);
     gpio_set_pull_mode(PIN_NUM_CS,   GPIO_PULLUP_ONLY);
 
     // 配置 SPI 总线参数
     spi_bus_config_t bus_cfg = {
         .mosi_io_num = PIN_NUM_MOSI,
         .miso_io_num = PIN_NUM_MISO,
         .sclk_io_num = PIN_NUM_CLK,
         .quadwp_io_num = -1,
         .quadhd_io_num = -1,
         .max_transfer_sz = 4000,
     };
     
     // 初始化 SPI2 主机
     ret = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
     if (ret != ESP_OK) {
         ESP_LOGE(TAG, "SPI 总线初始化失败: %s", esp_err_to_name(ret));
         return ret;
     }
 
     ESP_LOGI(TAG, "正在挂载 SD 卡到文件系统...");
     sdmmc_host_t host = SDSPI_HOST_DEFAULT();
     host.slot = SPI2_HOST; 
 
     // 【绝杀优化 2：强制降低 SPI 通信频率】
     // 5000 kHz (5MHz) 是杜邦线 + 廉价电平转换芯片组合下的最稳频率
     host.max_freq_khz = 5000; 
 
     sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
     slot_config.gpio_cs = PIN_NUM_CS;
     slot_config.host_id = host.slot;
 
     // 正式执行挂载
     ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &card);
     if (ret != ESP_OK) {
         ESP_LOGE(TAG, "SD 卡挂载失败！请检查接线或格式是否为 FAT32。错误码: 0x%x", ret);
         return ret;
     }
 
     ESP_LOGI(TAG, "✅ SD 卡初始化成功！卡片信息如下：");
     sdmmc_card_print_info(stdout, card); // 打印容量与扇区信息
     
     return ESP_OK;
 }
 
 // =========================================================
 // 2. 将照片数据存入 SD 卡
 // =========================================================
 esp_err_t bsp_sd_save_picture(camera_fb_t *fb) {
     // 健壮性检查：防止空指针导致系统崩溃
     if (!fb || !fb->buf || fb->len == 0) {
         ESP_LOGE(TAG, "接收到的图像数据为空，取消保存！");
         return ESP_FAIL;
     }
 
     // 生成递增的文件名，防止照片被覆盖
     static int pic_counter = 0;
     char file_name[64];
     sprintf(file_name, "%s/pic_%03d.jpg", MOUNT_POINT, pic_counter++);
 
     ESP_LOGI(TAG, "正在创建文件: %s ...", file_name);
 
     // 以二进制只写模式打开文件
     FILE *file = fopen(file_name, "wb");
     if (file == NULL) {
         ESP_LOGE(TAG, "创建文件失败！可能 SD 卡已满或拔出。");
         return ESP_FAIL;
     }
 
     // 将显存中的 JPEG 图像流一次性写入文件
     size_t written = fwrite(fb->buf, 1, fb->len, file);
     
     // 【绝杀优化 3：铁铠甲级防丢失落盘机制】
     fflush(file);             // 步骤 A：清空 C 标准库的内部缓存区
     fsync(fileno(file));      // 步骤 B：指令强制底层文件系统将缓存刷入物理 Flash 硅片
     
     fclose(file); // 安全关闭文件描述符
 
     if (written == fb->len) {
         ESP_LOGI(TAG, "✅ 照片成功写入磁盘！大小: %zu 字节", written);
         return ESP_OK;
     } else {
         ESP_LOGE(TAG, "❌ 写入异常！预期写入 %zu 字节，实际仅写入 %zu 字节", fb->len, written);
         return ESP_FAIL;
     }
 }