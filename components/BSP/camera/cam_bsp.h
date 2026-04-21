#ifndef CAM_BSP_H
#define CAM_BSP_H

#include "esp_err.h"
#include "esp_camera.h"

// 对外暴露的 3 个核心接口
esp_err_t bsp_camera_init(void);                 // 初始化摄像头
camera_fb_t* bsp_camera_take_picture(void);      // 拍照并获取图像指针
void bsp_camera_return_fb(camera_fb_t *fb);      // 释放图像内存

#endif