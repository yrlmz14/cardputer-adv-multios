idf_component_register(
    SRCS "win32_runtime.c"
         "memory_esp32.c"
         "apiset.c"
         "cpu.c"
         "hle_dispatch.c"
         "kernel32_base.c"
         "kernel32_win7_10.c"
         "msvcrt_thunks.c"
         "pe_loader.c"
         "sync.c"
         "teb_peb.c"
         "ucrt_thunks.c"
         "user32_thunks.c"
         "gdi_adv_thunks.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "win32_inc"
    EMBED_FILES "test_apiset.exe" "test_win7.exe" "win32_gui_demo.exe" "win32_calc.exe"
    REQUIRES hal_adv pthread
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-function -Wno-unused-variable -Wno-format -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast)
