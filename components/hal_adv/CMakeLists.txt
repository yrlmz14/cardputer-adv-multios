idf_component_register(
    SRCS "hal_adv.c" "hal_periph.c" "hal_screenshot.c" "hal_wifi_modem.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_driver_spi esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_driver_uart fatfs sdmmc wear_levelling nvs_flash esp_timer esp_wifi esp_netif esp_event lwip
)
