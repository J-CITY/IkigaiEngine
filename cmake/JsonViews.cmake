include_guard(GLOBAL)
option(USE_JSON_VIEWS "Enable JSON windows when the editor or cheats provide ImGui" ON)

function(ikigai_configure_json_views target)
    target_compile_definitions(${target} PRIVATE USE_JSON_VIEWS=$<AND:${USE_IMGUI},$<BOOL:${USE_JSON_VIEWS}>>)
endfunction()
