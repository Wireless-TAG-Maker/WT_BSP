cmake_minimum_required(VERSION 3.22)

set(required_drivers)
if(EXISTS "${PROJECT_DIR}/sdkconfig.defaults")
    file(STRINGS "${PROJECT_DIR}/sdkconfig.defaults" features REGEX "^CONFIG_WT_BSP_ENABLE_[A-Z0-9_]+=y$")
    foreach(feature IN LISTS features)
        string(REGEX REPLACE "^CONFIG_WT_BSP_ENABLE_(.*)=y$" "\\1" driver "${feature}")
        string(TOLOWER "${driver}" driver)
        list(APPEND required_drivers "${driver}")
    endforeach()
endif()

file(GLOB manifests LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/boards/*/board.json")
set(boards)
set(targets)
foreach(manifest IN LISTS manifests)
    file(READ "${manifest}" board_json)
    string(JSON device_count LENGTH "${board_json}" devices)
    set(missing_drivers ${required_drivers})
    set(index 0)
    while(index LESS device_count AND missing_drivers)
        string(JSON driver GET "${board_json}" devices ${index} driver)
        list(REMOVE_ITEM missing_drivers "${driver}")
        math(EXPR index "${index} + 1")
    endwhile()
    if(NOT missing_drivers)
        get_filename_component(board_dir "${manifest}" DIRECTORY)
        get_filename_component(board "${board_dir}" NAME)
        string(JSON target GET "${board_json}" target)
        list(APPEND boards "${board}")
        list(APPEND targets "${target}")
    endif()
endforeach()

list(LENGTH boards board_count)
if(board_count EQUAL 0)
    message(FATAL_ERROR "No board provides the peripherals enabled by this example.")
endif()

message("Supported boards:")
set(number 0)
foreach(board target IN ZIP_LISTS boards targets)
    math(EXPR number "${number} + 1")
    message("  ${number}. ${board} (${target})")
endforeach()

set(read_number [=[
import sys

count = int(sys.argv[1])
for line in sys.stdin:
    choice = line.strip()
    if choice.isdecimal() and len(choice) <= len(sys.argv[1]) and 1 <= int(choice) <= count:
        print(int(choice))
        break
    print(f"Enter a number from 1 to {count}:", file=sys.stderr, flush=True)
else:
    raise SystemExit("No board was selected.")
]=])
message("Select a board by number:")
execute_process(COMMAND "${PYTHON}" -c "${read_number}" "${board_count}"
    OUTPUT_VARIABLE selection OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)

math(EXPR index "${selection} - 1")
list(GET boards ${index} board)
list(GET targets ${index} target)
if(DEFINED ENV{IDF_TARGET} AND NOT "$ENV{IDF_TARGET}" STREQUAL "" AND NOT "$ENV{IDF_TARGET}" STREQUAL "${target}")
    message(FATAL_ERROR "Unset IDF_TARGET before selecting ${board}.")
endif()

string(REPLACE "-" "_" board_id "${board}")
set(settings "CONFIG_IDF_TARGET=\"${target}\"" "CONFIG_WT_BSP_BOARD_${board_id}=y")
set(defaults "${CMAKE_CURRENT_LIST_DIR}/boards/${board}/sdkconfig.defaults")
if(EXISTS "${defaults}")
    file(STRINGS "${defaults}" board_settings REGEX "^(CONFIG_|# CONFIG_)")
    list(APPEND settings ${board_settings})
endif()

file(STRINGS "${SDKCONFIG}" current_settings)
set(changed_settings ${settings})
foreach(setting IN LISTS settings)
    if(setting IN_LIST current_settings)
        list(REMOVE_ITEM changed_settings "${setting}")
    endif()
endforeach()

if(NOT target STREQUAL CURRENT_TARGET)
    # Protect the project and sdkconfig, including symlinks into the build tree.
    file(REAL_PATH "${BUILD_DIR}" build_root)
    foreach(path IN ITEMS "${PROJECT_DIR}" "${SDKCONFIG}")
        file(REAL_PATH "${path}" resolved_path)
        cmake_path(IS_PREFIX BUILD_DIR "${path}" NORMALIZE in_build)
        cmake_path(IS_PREFIX build_root "${resolved_path}" NORMALIZE resolves_in_build)
        if(in_build OR resolves_in_build)
            message(FATAL_ERROR "Cannot run fullclean: ${path} must be outside ${BUILD_DIR}.")
        endif()
    endforeach()

    # Clean all target-specific outputs before changing sdkconfig. Disable the
    # component manager only for fullclean so it keeps managed_components.
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env IDF_COMPONENT_MANAGER=0
                "${PYTHON}" "$ENV{IDF_PATH}/tools/idf.py" -C "${PROJECT_DIR}" -B "${BUILD_DIR}" fullclean
        WORKING_DIRECTORY "${PROJECT_DIR}"
        COMMAND_ERROR_IS_FATAL ANY)
endif()

if(changed_settings)
    string(JOIN "\n" config ${settings})
    file(COPY_FILE "${SDKCONFIG}" "${SDKCONFIG}.old" ONLY_IF_DIFFERENT)
    file(WRITE "${SDKCONFIG}.tmp" "${config}\n")
    file(RENAME "${SDKCONFIG}.tmp" "${SDKCONFIG}")
endif()
message("Selected ${board} (${target}).")
