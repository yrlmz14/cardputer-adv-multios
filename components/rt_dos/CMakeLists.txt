idf_component_register(
    SRCS "dos_adapters.cpp"
         "cpu.cpp"
         "disk.cpp"
         "i8253.cpp"
         "i8259.cpp"
         "i8237.cpp"
         "ports.cpp"
         "render.cpp"
         "video.cpp"
         "timing.cpp"
         "fake86_mouse.cpp"
         "input.cpp"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "dos_inc"
    REQUIRES hal_adv jev_cmd wear_levelling esp_partition
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -fno-strict-aliasing -w)
