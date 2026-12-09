idf_component_register(
    SRCS "mjs_loader.c"
    INCLUDE_DIRS "include"
    REQUIRES mqjs_engine
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Os -Wno-unused-parameter)
