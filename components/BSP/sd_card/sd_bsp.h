#ifndef SD_BSP_H
#define SD_BSP_H

#include "esp_err.h"
#include "esp_camera.h"

// 初始化 SD 卡并挂载文件系统
esp_err_t bsp_sd_init(void);

// 将摄像头的图像数据保存为 JPG 文件
esp_err_t bsp_sd_save_picture(camera_fb_t *fb);

#endif