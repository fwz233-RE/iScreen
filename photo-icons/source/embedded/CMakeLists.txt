set(APP_PATH "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(APP_NAME "${APP_PATH}" NAME)
get_filename_component(ISCREEN_SHARED "${APP_PATH}/../../../source/embedded" ABSOLUTE)

add_library(${EXAMPLE_LIB})
target_sources(${EXAMPLE_LIB} PRIVATE
    "${APP_PATH}/src/tuya_app_main.c"
    "${APP_PATH}/src/photo_gallery.c"
    "${APP_PATH}/src/photo_render.c"
    "${ISCREEN_SHARED}/src/iscreen_board_startup.c"
    "${ISCREEN_SHARED}/src/iscreen_orientation.c"
    "${ISCREEN_SHARED}/src/iscreen_auto_rotate.c"
)
target_include_directories(${EXAMPLE_LIB} PRIVATE
    "${APP_PATH}/include" "${APP_PATH}/../../art" "${ISCREEN_SHARED}/include"
)
target_compile_definitions(${EXAMPLE_LIB} PRIVATE LV_CONF_INCLUDE_SIMPLE)
set_source_files_properties("${APP_PATH}/src/photo_render.c" PROPERTIES COMPILE_OPTIONS "-O2")

# Older versions of the Waveshare BSP use TP_INT (P42) as reset. Apply the
# correction to a build-local copy. P43 is TP_RST on this board revision.
set(board WAVESHARE_T5AI_TOUCH_AMOLED_1_75)
if(TARGET ${board})
    set(board_source "${TOP_SOURCE_DIR}/boards/T5AI/${board}/board_com_api.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${board_source}")
    file(READ "${board_source}" board_code)
    if(board_code MATCHES "#define BOARD_TP_RST_PIN[ \t]+TUYA_GPIO_NUM_42([ \t\r\n]|$)")
        string(REGEX REPLACE "(#define BOARD_TP_RST_PIN[ \t]+)TUYA_GPIO_NUM_42"
                             "\\1TUYA_GPIO_NUM_43" board_code "${board_code}")
        set(board_fixed "${CMAKE_CURRENT_BINARY_DIR}/photo_board_com_api.c")
        file(CONFIGURE OUTPUT "${board_fixed}" CONTENT "@board_code@" @ONLY)
        set_source_files_properties("${board_source}" TARGET_DIRECTORY ${board} PROPERTIES HEADER_FILE_ONLY TRUE)
        target_sources(${board} PRIVATE "${board_fixed}")
    endif()
endif()
