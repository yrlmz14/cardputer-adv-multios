idf_component_register(
    SRCS "mac_runtime.c"
         "umac/main.c" "umac/disc.c" "umac/rom.c" "umac/scc.c" "umac/via.c"
         "musashi/m68kcpu.c" "musashi/m68kops.c"
    INCLUDE_DIRS "include" "umac" "musashi"
    REQUIRES hal_adv spi_flash esp_partition
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    UMAC_MEMSIZE=128
    DISP_WIDTH=512
    DISP_HEIGHT=342
    ENABLE_DASM=0
    MUSASHI_CNF="m68kconf.h"
)
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Os
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-unused-but-set-variable
    -Wno-sign-compare
    -Wno-implicit-fallthrough
    -Wno-shift-negative-value
    -Wno-parentheses
    -Wno-format
    -Wno-strict-aliasing
)
