idf_build_get_property(wt_bsp_build_dir BUILD_DIR)
idf_build_get_property(wt_bsp_python PYTHON)

set(wt_bsp_generator "${CMAKE_CURRENT_LIST_DIR}/tools/generate_board.py")
set(wt_bsp_boards_dir "${CMAKE_CURRENT_LIST_DIR}/boards")
set(wt_bsp_driver_schema "${CMAKE_CURRENT_LIST_DIR}/driver_schema.json")
set(wt_bsp_generated_dir "${wt_bsp_build_dir}/wt_bsp_generated")
set(wt_bsp_kconfig_dir "${wt_bsp_generated_dir}/kconfig")

function(wt_bsp_generate_board_files output_dir)
    execute_process(
        COMMAND "${wt_bsp_python}" "${wt_bsp_generator}"
            --boards-dir "${wt_bsp_boards_dir}"
            --driver-schema "${wt_bsp_driver_schema}"
            --output-dir "${output_dir}"
            ${ARGN}
        COMMAND_ERROR_IS_FATAL ANY
    )
endfunction()

set(wt_bsp_sources "src/wt_bsp.c" "src/wt_bsp_board.c")
set(wt_bsp_include_dirs "include")

if(CMAKE_BUILD_EARLY_EXPANSION)
    # ESP-IDF needs the board choice before it can evaluate the feature dependencies.
    wt_bsp_generate_board_files("${wt_bsp_kconfig_dir}")
else()
    file(GLOB wt_bsp_board_files LIST_DIRECTORIES false CONFIGURE_DEPENDS
        "${wt_bsp_boards_dir}/*/board.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${wt_bsp_generator}" "${wt_bsp_driver_schema}" ${wt_bsp_board_files})

    if("${CONFIG_WT_BSP_BOARD_NAME}" STREQUAL "")
        idf_build_get_property(wt_bsp_target IDF_TARGET)
        message(FATAL_ERROR "No WT BSP board selected for ESP-IDF target '${wt_bsp_target}'.")
    endif()
    if(NOT "${wt_bsp_boards_dir}/${CONFIG_WT_BSP_BOARD_NAME}/board.json" IN_LIST wt_bsp_board_files)
        message(FATAL_ERROR "Selected WT BSP board '${CONFIG_WT_BSP_BOARD_NAME}' has no board.json.")
    endif()

    set(wt_bsp_board_dir "${wt_bsp_generated_dir}/boards/${CONFIG_WT_BSP_BOARD_NAME}")
    idf_build_get_property(wt_bsp_sdkconfig_json SDKCONFIG_JSON)
    # Applications include the generated device enums through wt_bsp.h.
    wt_bsp_generate_board_files("${wt_bsp_board_dir}"
        --board "${CONFIG_WT_BSP_BOARD_NAME}"
        --sdkconfig-json "${wt_bsp_sdkconfig_json}")
    list(APPEND wt_bsp_sources "${wt_bsp_board_dir}/board.c")
    list(APPEND wt_bsp_include_dirs "${wt_bsp_board_dir}")
endif()

idf_component_register(
    SRCS ${wt_bsp_sources}
    INCLUDE_DIRS ${wt_bsp_include_dirs}
    PRIV_INCLUDE_DIRS "src"
    KCONFIG_PROJBUILD "${wt_bsp_kconfig_dir}/Kconfig.projbuild"
    REQUIRES esp_common
    PRIV_REQUIRES log
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(wt_bsp_project_dir PROJECT_DIR)
    idf_build_get_property(wt_bsp_sdkconfig SDKCONFIG)
    idf_build_get_property(wt_bsp_target IDF_TARGET)
    add_custom_target(set-board
        COMMAND "${CMAKE_COMMAND}"
            "-DPROJECT_DIR=${wt_bsp_project_dir}" "-DBUILD_DIR=${wt_bsp_build_dir}"
            "-DSDKCONFIG=${wt_bsp_sdkconfig}" "-DCURRENT_TARGET=${wt_bsp_target}"
            "-DPYTHON=${wt_bsp_python}" -P "${CMAKE_CURRENT_LIST_DIR}/set_board.cmake"
        USES_TERMINAL
        VERBATIM
    )
endif()
