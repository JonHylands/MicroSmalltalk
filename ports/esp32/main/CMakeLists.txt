set(ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(CORE objmem gc interp process exceptions prims compiler print floats classes image api link debug i2c table settings prims_net prims_draw third_party/tjpgd sockets)
list(TRANSFORM CORE PREPEND ${ROOT}/src/)
list(TRANSFORM CORE APPEND .c)

idf_component_register(
    SRCS main.c console.c start_esp32.c hal_esp32.c bus_esp32.c count_esp32.c sound_esp32.c radio_esp32.c tls_esp32.c bluetooth_esp32.c ${ROOT}/ports/port.c ${CORE} ${ROOT}/build/base_image.c
    INCLUDE_DIRS . ${ROOT}/ports ${ROOT}/src
    PRIV_REQUIRES esp_adc esp_driver_gptimer esp_driver_i2c esp_driver_i2s esp_driver_mcpwm esp_driver_pcnt esp_driver_ledc esp_driver_spi esp_driver_uart esp_driver_gpio esp_driver_rmt esp_driver_usb_serial_jtag esp_partition esp_timer esp_psram esp_hw_support
        esp_wifi esp_netif esp_event nvs_flash lwip mbedtls pthread bt)

# The base classes are compiled on this computer.
file(GLOB LIB ${ROOT}/lib/*.st)
file(GLOB VM_FILES ${ROOT}/src/*.[ch] ${ROOT}/tools/*.[ch])
add_custom_command(OUTPUT ${ROOT}/build/base_image.c
    COMMAND make -C ${ROOT} build/base_image.c build/base.img
    DEPENDS ${LIB} ${VM_FILES} VERBATIM)

# The asserts are for the tests on Linux.
# uint32_t is unsigned long here, the same size as the unsigned %u expects.
set_source_files_properties(${CORE} PROPERTIES COMPILE_OPTIONS "-Wno-format;-Wno-unused;-DNDEBUG")
target_compile_definitions(${COMPONENT_LIB} PRIVATE MST_NETWORK)
# ESP-IDF turns jump tables off, which makes the bytecode switch crawl.
set_property(SOURCE ${ROOT}/src/interp.c ${ROOT}/src/process.c APPEND PROPERTY COMPILE_OPTIONS "-fjump-tables" "-ftree-switch-conversion")
# start_esp32.c takes a note first.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
if(MST_TEST_HOOKS) # idf.py -D MST_TEST_HOOKS=1, for tests/buses_on_board.py and others
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MST_TEST_HOOKS)
endif()
