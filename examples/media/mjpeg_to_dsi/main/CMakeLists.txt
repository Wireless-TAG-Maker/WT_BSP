idf_component_register(SRCS "mjpeg_to_dsi.c"
                       PRIV_REQUIRES wt_bsp wt_pipeline freertos log)

set(source_mp4 "${CMAKE_CURRENT_LIST_DIR}/../assets/animation.mp4")
set(converter "${CMAKE_CURRENT_LIST_DIR}/../tools/mp4_to_mjpeg.py")
set(animation_dir "${CMAKE_CURRENT_BINARY_DIR}/animation")
set(animation_stream "${animation_dir}/animation.mjpeg")
set(animation_index "${animation_dir}/animation_frames.h")
idf_build_get_property(idf_python PYTHON)

# 选板只生成构建规则。MP4 或脚本更新时才重新转码，生成物随构建目录清理。
add_custom_command(OUTPUT "${animation_stream}" "${animation_index}"
                   COMMAND "${idf_python}" "${converter}" "${source_mp4}" "${animation_dir}"
                   DEPENDS "${source_mp4}" "${converter}"
                   COMMENT "Converting animation.mp4 to indexed MJPEG"
                   VERBATIM)
target_include_directories(${COMPONENT_LIB} PRIVATE "${animation_dir}")
set_source_files_properties("mjpeg_to_dsi.c" PROPERTIES OBJECT_DEPENDS "${animation_index}")
target_add_binary_data(${COMPONENT_LIB} "${animation_stream}" BINARY RENAME_TO animation_mjpeg)
