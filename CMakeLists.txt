cmake_minimum_required(VERSION 3.20)
project(moonchip C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(MCH_BUILD_TESTS "Build unit tests" ON)
option(MCH_BUILD_TOOLS "Build offline render and verification tools" ON)
option(MCH_ENABLE_SANITIZERS "Enable ASan + UBSan (Linux GCC/Clang)" OFF)
option(MCH_BUILD_WEB "Build Emscripten WebAssembly module" OFF)

if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Werror)
    if (MCH_ENABLE_SANITIZERS)
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

file(GLOB_RECURSE MCH_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/core/*.c"
)

add_library(mch_core STATIC ${MCH_CORE_SOURCES})
target_include_directories(mch_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
)
if (UNIX AND NOT EMSCRIPTEN)
    target_link_libraries(mch_core PUBLIC m)
endif()

if (MCH_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    add_library(mch_hal_test STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/test/mch_hal_test.c"
    )
    target_include_directories(mch_hal_test PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
    )

    function(mch_add_test name src)
        add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/${src}")
        target_include_directories(${name} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mch_test"
            "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        )
        target_link_libraries(${name} PRIVATE mch_core mch_hal_test)
        if (UNIX AND NOT APPLE)
            target_link_libraries(${name} PRIVATE m)
        endif()
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    mch_add_test(test_moonchip_core tests/unit/test_moonchip_core.c)
endif()

if (MCH_BUILD_TOOLS AND NOT EMSCRIPTEN)
    add_executable(mch_verify "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_suite/mch_verify.c")
    target_link_libraries(mch_verify PRIVATE mch_core)
    if (UNIX AND NOT APPLE)
        target_link_libraries(mch_verify PRIVATE m)
    endif()
    set_target_properties(mch_verify PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
endif()

if (EMSCRIPTEN OR MCH_BUILD_WEB)
    add_executable(moonchip_web "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/main_web.c")
    target_include_directories(moonchip_web PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/hal")
    target_link_libraries(moonchip_web PRIVATE mch_core)
    set_target_properties(moonchip_web PROPERTIES OUTPUT_NAME "moonchip" SUFFIX ".js")
    target_link_options(moonchip_web PRIVATE
        "-sMODULARIZE=1"
        "-sEXPORT_NAME=MoonChipModule"
        "-sALLOW_MEMORY_GROWTH=1"
        "-sEXPORTED_FUNCTIONS=['_malloc','_free','_mch_web_init','_mch_web_process','_mch_web_service','_mch_web_render','_mch_web_fb_rgba','_mch_web_button','_mch_web_key','_mch_web_encoder','_mch_web_btn_led','_mch_web_key_led']"
        "-sEXPORTED_RUNTIME_METHODS=['HEAPF32','HEAPU8']"
    )
endif()
