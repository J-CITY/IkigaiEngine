cmake_minimum_required(VERSION 3.22)
project(IkigaiAssetValidator LANGUAGES CXX)

set(engine "${CMAKE_CURRENT_LIST_DIR}/../../../src/engine")
set(third_party "${CMAKE_CURRENT_LIST_DIR}/../../../3rd")
add_executable(ikigai_asset_validator
    main.cpp
    "${engine}/resourceModule/assetDependencyGraph.cpp"
    "${engine}/resourceModule/assetDependencyScanner.cpp"
    "${engine}/resourceModule/contentPackRoots.cpp"
    "${engine}/resourceModule/fileSystem/virtualPath.cpp"
    "${engine}/resourceModule/shaderInclude.cpp")
target_compile_features(ikigai_asset_validator PRIVATE cxx_std_20)
target_compile_definitions(ikigai_asset_validator PRIVATE IKIGAI_ASSET_VALIDATOR_STANDALONE)
target_include_directories(ikigai_asset_validator PRIVATE "${engine}")
target_include_directories(ikigai_asset_validator SYSTEM PRIVATE
    "${third_party}/json/include"
    "${third_party}/nameof/include"
    "${third_party}/magic_enum/include/magic_enum"
    "${third_party}/serdepp/include")
if(MINGW)
    target_link_options(ikigai_asset_validator PRIVATE -municode)
endif()
set_target_properties(ikigai_asset_validator PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>")
