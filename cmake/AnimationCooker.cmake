# Host tool shares only the CPU import and clip code with the engine.
if(TARGET assimp AND NOT CMAKE_CROSSCOMPILING AND platform MATCHES "^(windows|linux|mac)$")
    add_executable(IkigaiAnimationCooker EXCLUDE_FROM_ALL
        "${CMAKE_CURRENT_LIST_DIR}/../utils/tools/animationCooker.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/resourceModule/parser/assimpAnimation.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/skeletalModule/animation.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/skeletalModule/animationInstance.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/skeletalModule/motionMatching.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/skeletalModule/animationCodec.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../src/engine/skeletalModule/skeleton.cpp")
    target_compile_features(IkigaiAnimationCooker PRIVATE cxx_std_20)
    target_compile_definitions(IkigaiAnimationCooker PRIVATE NOMINMAX)
    target_include_directories(IkigaiAnimationCooker PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../src/engine")
    target_link_libraries(IkigaiAnimationCooker PRIVATE assimp)
    set_target_properties(IkigaiAnimationCooker PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<CONFIG>")
    get_target_property(assimp_type assimp TYPE)
    if(WIN32 AND assimp_type STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET IkigaiAnimationCooker POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:assimp>
                $<TARGET_FILE_DIR:IkigaiAnimationCooker> VERBATIM)
    endif()
endif()
