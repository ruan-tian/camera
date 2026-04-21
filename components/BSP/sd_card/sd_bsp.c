#include "sd_bsp.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/spi_master.h"
#include <string.h>
#include "driver/gpio.h"
#include <dirent.h>
#include <stdlib.h>

static const char *TAG = "SD_BSP";

#define PIN_NUM_MOSI  1
#define PIN_NUM_MISO  2
#define PIN_NUM_CLK   8
#define PIN_NUM_CS    9

#define MOUNT_POINT "/sdcard"

static sdmmc_card_t *card;
static int pic_counter = 0;

static int bsp_sd_scan_max_pic_index(void) {
    int max_idx = 0;
    DIR *dir = opendir(MOUNT_POINT);
    if (!dir) {
        ESP_LOGW(TAG, "无法打开目录，从0开始计数");
        return 0;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        char prefix[] = "pic_";
        char suffix[] = ".jpg";
        char *name = entry->d_name;

        if (strncmp(name, prefix, strlen(prefix)) == 0 &&
            strstr(name, suffix) != NULL) {

            char num_str[4] = {0};
            strncpy(num_str, name + strlen(prefix), 3);
            int idx = atoi(num_str);

            if (idx > max_idx) {
                max_idx = idx;
            }
        }
    }
    closedir(dir);
    ESP_LOGI(TAG, "扫描到最大照片序号: %d", max_idx);
    return max_idx + 1;
}

esp_err_t bsp_sd_init(void) {
    esp_err_t ret;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,  // ❌ 禁止格式化！防止删照片
        .max_files = 5,
        .allocation_unit_size = 16 * 1024
    };

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = PIN_NUM_MISO,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    ret = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI初始化失败: %s", esp_err_to_name(ret));
        return ret;
    }

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = 5000;

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = PIN_NUM_CS;
    slot_config.host_id = host.slot;

    ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SD卡挂载失败: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SD卡初始化成功");
    sdmmc_card_print_info(stdout, card);

    // 开机扫描已有照片，不覆盖
    pic_counter = bsp_sd_scan_max_pic_index();

    return ESP_OK;
}

esp_err_t bsp_sd_save_picture(camera_fb_t *fb) {
    if (!fb || !fb->buf) {
        ESP_LOGE(TAG, "图像数据为空");
        return ESP_FAIL;
    }

    char file_name[64];
    sprintf(file_name, "%s/pic_%03d.jpg", MOUNT_POINT, pic_counter++);

    FILE *file = fopen(file_name, "wb");
    if (!file) {
        ESP_LOGE(TAG, "创建文件失败");
        return ESP_FAIL;
    }

    size_t written = fwrite(fb->buf, 1, fb->len, file);

    // 只保留这一行，足够写入SD卡（修复编译错误）
    fflush(file);

    fclose(file);

    if (written == fb->len) {
        ESP_LOGI(TAG, "✅ 照片保存成功: %s", file_name);
        return ESP_OK;
    } else {
        ESP_LOGE(TAG, "❌ 写入失败");
        return ESP_FAIL;
    }
}