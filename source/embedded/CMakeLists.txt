##
# @file CMakeLists.txt
# @brief
#/

set(APP_PATH ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(APP_NAME ${APP_PATH} NAME)

aux_source_directory(${APP_PATH}/src APP_SRC)
# Historical wake-training sources are excluded from the SDK wake firmware.
list(FILTER APP_SRC EXCLUDE REGEX "/iscreen_kefu_(model|wake)\\.cc$")

set(APP_INC ${APP_PATH}/include)
set(APP_OPTIONS "-DLV_CONF_INCLUDE_SIMPLE")

add_library(${EXAMPLE_LIB})
message(STATUS "EXAMPLE_LIB:${APP_PATH}")

target_sources(${EXAMPLE_LIB} PRIVATE ${APP_SRC})
target_include_directories(${EXAMPLE_LIB} PRIVATE ${APP_INC} ${APP_PATH}/scenes)
target_compile_options(${EXAMPLE_LIB} PRIVATE ${APP_OPTIONS})
target_compile_definitions(${EXAMPLE_LIB} PRIVATE ISCREEN_NATIVE_SCENES=1)
set_source_files_properties(${APP_PATH}/src/iscreen_cards.c PROPERTIES COMPILE_OPTIONS "-Os")

# The Waveshare board manifest identifies P42 as TP_INT and P43 as TP_RST.
# Correct the older SDK board source for this build without editing the shared SDK.
set(ISCREEN_BOARD WAVESHARE_T5AI_TOUCH_AMOLED_1_75)
if(TARGET ${ISCREEN_BOARD})
    set(board_source "${TOP_SOURCE_DIR}/boards/T5AI/${ISCREEN_BOARD}/board_com_api.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${board_source}")
    file(READ "${board_source}" board_code)
    if(board_code MATCHES "#define BOARD_TP_RST_PIN[ \t]+TUYA_GPIO_NUM_42([ \t\r\n]|$)")
        string(REGEX REPLACE "(#define BOARD_TP_RST_PIN[ \t]+)TUYA_GPIO_NUM_42"
               "\\1TUYA_GPIO_NUM_43" board_code "${board_code}")
        set(board_fixed "${CMAKE_CURRENT_BINARY_DIR}/iscreen_board_com_api.c")
        file(CONFIGURE OUTPUT "${board_fixed}" CONTENT "@board_code@" @ONLY)
        set_source_files_properties("${board_source}" TARGET_DIRECTORY ${ISCREEN_BOARD}
                                    PROPERTIES HEADER_FILE_ONLY TRUE)
        target_sources(${ISCREEN_BOARD} PRIVATE "${board_fixed}")
    endif()
endif()

# Native scenes are part of the USB-only firmware. Animation playback is local.
include("${APP_PATH}/scenes/catalogue.cmake")
set(ISCREEN_SCENE_RENDERERS
    ${APP_PATH}/scenes/halftone.c
    ${APP_PATH}/scenes/asset-inflate.c
    ${ISCREEN_SCENE_PORTS}
)
set_source_files_properties(${ISCREEN_SCENE_RENDERERS} PROPERTIES COMPILE_OPTIONS "-O2")

# Keep the renderer set within the board's OTA partition. The previous
# -O3 overrides made the final compressed image exceed the OTA slot.
set_source_files_properties(
    ${APP_PATH}/scenes/halftone.c
    ${APP_PATH}/scenes/cascades-scenes.cc
    ${APP_PATH}/scenes/fern-fractal.cc
    ${APP_PATH}/scenes/nature-growth.cc
    ${APP_PATH}/scenes/painted-landscapes.cc
    ${APP_PATH}/scenes/photo-scenes.cc
    ${APP_PATH}/scenes/strip-solids.cc
    ${APP_PATH}/scenes/water-weather.cc
    PROPERTIES COMPILE_OPTIONS "-Os"
)

# Use size optimization on these renderers to fit the board's OTA slot.
set_source_files_properties(
    ${APP_PATH}/scenes/arc-morph-city.cc
    ${APP_PATH}/scenes/asset-inflate.c
    ${APP_PATH}/scenes/city-night-scenes.cc
    ${APP_PATH}/scenes/eastern-landmarks.cc
    ${APP_PATH}/scenes/india-glyphs.cc
    ${APP_PATH}/scenes/neon-winter-scenes.cc
    ${APP_PATH}/scenes/night-savanna-grids.cc
    ${APP_PATH}/scenes/planet-outposts.cc
    ${APP_PATH}/scenes/rustic-fields.cc
    ${APP_PATH}/scenes/space-outposts.cc
    PROPERTIES COMPILE_OPTIONS "-Os"
)

# The AP SDK's performance vote needs its generated board configuration.
set(ISCREEN_T5_OS ${TOP_SOURCE_DIR}/platform/T5AI/t5_os)
set(ISCREEN_AP_CONFIG ${ISCREEN_T5_OS}/build/bk7258/tuya_app/bk7258_ap/config)
if(EXISTS ${ISCREEN_AP_CONFIG}/sdkconfig.h)
    set_source_files_properties(${APP_PATH}/scenes/scene_player.c PROPERTIES
        COMPILE_DEFINITIONS ISCREEN_SCENE_PERFORMANCE_VOTE=1
        INCLUDE_DIRECTORIES "${ISCREEN_AP_CONFIG};${ISCREEN_T5_OS}/ap/middleware/soc/bk7258_ap/hal;${ISCREEN_T5_OS}/ap/middleware/soc/bk7258_ap/soc;${ISCREEN_T5_OS}/ap/middleware/soc/common/soc/include;${ISCREEN_T5_OS}/ap/middleware/soc/common/hal/include")
endif()

# Optional diagnostic prefix, followed by the rest of the shuffled list.
if(NOT "$ENV{ISCREEN_NATIVE_QA_FIRST}" STREQUAL "")
    if(NOT "$ENV{ISCREEN_NATIVE_QA_FIRST}" MATCHES "^[a-z0-9-]+(,[a-z0-9-]+)*$")
        message(FATAL_ERROR "ISCREEN_NATIVE_QA_FIRST must contain comma-separated scene identifiers")
    endif()
    set_property(SOURCE ${APP_PATH}/scenes/scene_player.c APPEND PROPERTY
        COMPILE_DEFINITIONS ISCREEN_NATIVE_QA_FIRST="$ENV{ISCREEN_NATIVE_QA_FIRST}")
endif()

target_sources(${EXAMPLE_LIB} PRIVATE
    ${APP_PATH}/scenes/scene_player.c
    ${APP_PATH}/scenes/catalogue.c
    ${ISCREEN_SCENE_RENDERERS}
)
