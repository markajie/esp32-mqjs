idf_component_register(
    SRCS "mjs_module_web.c"
    INCLUDE_DIRS "include"
    REQUIRES mqjs_engine esp_http_server
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Os -Wno-unused-parameter)

# File manager UI served at GET / (embedded as _binary_manager_html_start).
target_add_binary_data(${COMPONENT_LIB} "manager.html" TEXT)
target_add_binary_data(${COMPONENT_LIB} "audio.html" TEXT)
