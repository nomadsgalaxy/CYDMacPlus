# Host build of the Tiny Mac UI: same app code and LVGL as the firmware,
# rendered into a framebuffer and driven over stdin/stdout by tools/fake_mac.py.
cmake_minimum_required(VERSION 3.16)
project(tinymac_sim C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# LVGL and ArduinoJson come from PlatformIO's download, so both builds use
# exactly the same library versions. Run `pio pkg install` in firmware/ first.
set(LIBDEPS "${CMAKE_SOURCE_DIR}/../firmware/.pio/libdeps/esp32dev" CACHE PATH "PlatformIO libdeps")
set(FW "${CMAKE_SOURCE_DIR}/../firmware/src")

file(GLOB_RECURSE LVGL_SRC "${LIBDEPS}/lvgl/src/*.c")
add_library(lvgl STATIC ${LVGL_SRC})
target_include_directories(lvgl PUBLIC "${LIBDEPS}/lvgl" "${LIBDEPS}/lvgl/src" "${FW}")
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE=1)

file(GLOB FONTS "${FW}/fonts/*.c")
add_executable(tinymac_sim sim_main.cpp ${FW}/app.cpp ${FW}/art.cpp ${FW}/icons.cpp ${FW}/chime.cpp ${FONTS})
target_include_directories(tinymac_sim PRIVATE "${FW}" "${LIBDEPS}/ArduinoJson/src")
target_link_libraries(tinymac_sim lvgl m)
