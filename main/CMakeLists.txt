idf_component_register(
    SRCS "main.c" "sd_browser.c"
    INCLUDE_DIRS "."
    REQUIRES hal_adv jev_cmd rt_dos rt_linux rt_win32 rt_unix rt_mac esp_system
)
