# 定义你的源文件目录和头文件目录（"."代表当前 BSP 文件夹及其内部）
set(src_dirs 
            ble
            camera
            sd_card)
set(include_dirs 
            ble
            camera
            sd_card)

# 定义 BSP 组件依赖的系统基础模块
set(requires 
    esp_driver_gpio
    nvs_flash
    esp32-camera
    bt
    fatfs
    sdmmc
)

# 注册组件
idf_component_register(
    SRC_DIRS ${src_dirs}
    INCLUDE_DIRS ${include_dirs}
    REQUIRES ${requires}
)

# 编译优化选项
component_compile_options(-ffast-math -O3 -Wno-error -Wno-missing-braces)