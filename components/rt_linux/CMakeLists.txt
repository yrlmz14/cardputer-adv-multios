idf_component_register(
    SRCS "linux_runtime.c" "cpu_core.c" "elf_loader.c" "linux_hle.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "mini_sh.elf"
    REQUIRES hal_adv jev_cmd spi_flash esp_partition
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format)
