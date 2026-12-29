include_guard(GLOBAL)

# USE_IMGUI is 0, 1, or a configuration expression for a Debug-only overlay.
# Keep third-party include paths and backend flags on the optional dependency.
function(ikigai_configure_imgui target)
    if(NOT USE_IMGUI)
        return()
    endif()
    set(root "${THIRD_PARTY_DIR}/imgui/imgui")
    add_library(imgui STATIC EXCLUDE_FROM_ALL
        "${root}/imgui.cpp"
        "${root}/imgui_draw.cpp"
        "${root}/imgui_tables.cpp"
        "${root}/imgui_widgets.cpp"
        "${root}/misc/cpp/imgui_stdlib.cpp"
        "${root}/backends/imgui_impl_sdl3.cpp")
    target_include_directories(imgui PUBLIC "${root}" "${THIRD_PARTY_DIR}/imgui/IconFont")
    if(NOT EMSCRIPTEN)
        target_include_directories(imgui PRIVATE "${THIRD_PARTY_DIR}/SDL3/include")
    endif()
    if(USE_OPENGL OR IKIGAI_OPTIONS_PLATFORM STREQUAL "android")
        target_sources(imgui PRIVATE "${root}/backends/imgui_impl_opengl3.cpp")
    endif()
    if(USE_VULKAN)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ImGuiVulkan.cmake")
        ikigai_prepare_imgui_vulkan("${root}/backends" vulkan_source)
        target_sources(imgui PRIVATE "${vulkan_source}")
        target_include_directories(imgui PRIVATE "${THIRD_PARTY_DIR}/Vulkan-Headers/include")
        target_compile_definitions(imgui PRIVATE VK_NO_PROTOTYPES)
    endif()
    if(USE_DX12)
        target_sources(imgui PRIVATE "${root}/backends/imgui_impl_dx12.cpp")
    endif()
    if(USE_METAL)
        target_sources(imgui PRIVATE "${root}/backends/imgui_impl_metal.mm")
    endif()
    if(IKIGAI_OPTIONS_PLATFORM STREQUAL "ios")
        target_compile_options(imgui PRIVATE -Wno-deprecated-declarations -Wno-error=deprecated-declarations
            -Wno-error=format -Wno-error=format-security -Wno-format-security -w)
    elseif(IKIGAI_OPTIONS_PLATFORM STREQUAL "android")
        target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_ES3 IKIGAI_GLES_VERSION=${IKIGAI_GLES_VERSION})
    endif()
    # Visual Studio creates a ProjectReference across all configurations even
    # when the link is conditional. Also exclude the compilation units there.
    if(NOT USE_IMGUI STREQUAL "1")
        get_target_property(sources imgui SOURCES)
        list(TRANSFORM sources REPLACE "^(.+)$" "$<${USE_IMGUI}:\\1>")
        set_property(TARGET imgui PROPERTY SOURCES "${sources}")
    endif()
    target_link_libraries(${target} PRIVATE "$<${USE_IMGUI}:imgui>")
endfunction()

# The module collector needs plain paths to determine ownership. Apply per-config
# filters only after grouping, so a Release build never compiles Debug UI sources.
function(ikigai_select_ui_sources module files_var)
    if((module STREQUAL "editorModule" AND NOT USE_EDITOR) OR
       (module STREQUAL "imguiViewsModule" AND NOT USE_JSON_VIEWS))
        set(${files_var} "" PARENT_SCOPE)
        return()
    endif()
    set(condition "${USE_IMGUI}")
    set(pattern "^(.+)$")
    if(module STREQUAL "cheatModule")
        set(condition "${USE_CHEATS}")
        # Xcode requires a fixed source list. Visual Studio can link TARGET_OBJECTS
        # across configurations even when a source is excluded from compilation.
        # Every cheat file guards its contents and dependencies with #if USE_CHEATS.
        if((CMAKE_GENERATOR STREQUAL "Xcode" OR CMAKE_GENERATOR MATCHES "^Visual Studio") AND condition)
            set(condition 1)
        endif()
    elseif(module MATCHES "^render")
        set(pattern "^(.+/backends/[^/]+/imgui(Backend|Theme).*)$")
    elseif(NOT module STREQUAL "imguiViewsModule")
        return()
    endif()
    if(NOT condition)
        list(FILTER ${files_var} EXCLUDE REGEX "${pattern}")
    elseif(NOT condition STREQUAL "1")
        list(TRANSFORM ${files_var} REPLACE "${pattern}" "$<${condition}:\\1>")
    endif()
    set(${files_var} "${${files_var}}" PARENT_SCOPE)
endfunction()
