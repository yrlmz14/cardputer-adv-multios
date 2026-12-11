idf_component_register(
    SRCS "kb11.cxx" "kt11.cxx" "kw11.cxx" "unibus.cxx" "rk11.cxx" "kl11.cxx" "unix_runtime.cxx"
    INCLUDE_DIRS "include" "."
    REQUIRES hal_adv jev_cmd
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-but-set-variable -Wno-implicit-fallthrough -Wno-parentheses -Wno-format)
