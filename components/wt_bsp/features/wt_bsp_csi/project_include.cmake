# esp_cam_sensor 2.7.0's ECO5 SC2336 bright-scene gamma knots contain a
# final interval of 127. The ESP32-P4 ISP requires power-of-two intervals.
function(wt_bsp_csi_fix_sc2336_gamma)
    if(NOT CONFIG_CAMERA_SC2336_DEFAULT_IPA_JSON_CONFIGURATION_FILE OR CONFIG_ESP32P4_SELECTS_REV_LESS_V3)
        return()
    endif()

    idf_component_get_property(sensor_dir espressif__esp_cam_sensor COMPONENT_DIR)
    set(upstream_profile "${sensor_dir}/sensors/sc2336/cfg/sc2336_default_p4_eco5.json")
    idf_build_get_property(ipa_profiles ESP_IPA_JSON_CONFIG_FILE_PATH)
    list(FIND ipa_profiles "${upstream_profile}" profile_index)
    if(profile_index EQUAL -1)
        return()
    endif()

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${upstream_profile}")
    file(READ "${upstream_profile}" profile)
    string(JSON bright_curve ERROR_VARIABLE json_error GET "${profile}" SC2336 aen gamma table 2)
    if(json_error)
        return()
    endif()

    # Match the affected RGB tables before shifting the three knots by one level.
    string(JSON invalid_x GET "[2,4,8,10,12,14,22,38,42,58,60,92,93,97,129,255]")
    set(corrected_x "[2,4,8,10,12,14,22,38,42,58,60,92,94,96,128,255]")
    foreach(channel IN ITEMS red green blue)
        string(JSON channel_x ERROR_VARIABLE json_error GET "${bright_curve}" "${channel}" x)
        if(json_error OR NOT channel_x STREQUAL invalid_x)
            return()
        endif()
        string(JSON bright_curve SET "${bright_curve}" "${channel}" x "${corrected_x}")
    endforeach()

    string(JSON profile SET "${profile}" SC2336 aen gamma table 2 "${bright_curve}")
    set(corrected_profile "${CMAKE_BINARY_DIR}/wt_bsp_sc2336_eco5.json")
    file(CONFIGURE OUTPUT "${corrected_profile}" CONTENT "${profile}" @ONLY)
    list(REMOVE_AT ipa_profiles ${profile_index})
    list(INSERT ipa_profiles ${profile_index} "${corrected_profile}")
    idf_build_set_property(ESP_IPA_JSON_CONFIG_FILE_PATH "${ipa_profiles}")
endfunction()

wt_bsp_csi_fix_sc2336_gamma()
