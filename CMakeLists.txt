cmake_minimum_required(VERSION 3.15)

# The root VERSION file is the single source of truth for package metadata and
# runtime version reporting. CMake parses it and generates lyra/core/Version.hpp.
set(LYRA_VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
set(LYRA_VERSION_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/include/lyra/core/Version.hpp.in")
if(NOT EXISTS "${LYRA_VERSION_FILE}")
    message(FATAL_ERROR "Required version file is missing: ${LYRA_VERSION_FILE}")
endif()
if(NOT EXISTS "${LYRA_VERSION_TEMPLATE}")
    message(FATAL_ERROR "Required version header template is missing: ${LYRA_VERSION_TEMPLATE}")
endif()
file(READ "${LYRA_VERSION_FILE}" LYRA_VERSION_FILE_CONTENT)

string(REGEX MATCH "(^|\n)PROJECT_NAME=([^\r\n]+)" _project_name_match "${LYRA_VERSION_FILE_CONTENT}")
if(NOT _project_name_match)
    message(FATAL_ERROR "VERSION must define PROJECT_NAME=<name>")
endif()
set(LYRA_PROJECT_NAME "${CMAKE_MATCH_2}")

string(REGEX MATCH "(^|\n)VERSION=([0-9]+)\\.([0-9]+)(\\.([0-9]+))?" _version_match "${LYRA_VERSION_FILE_CONTENT}")
if(NOT _version_match)
    message(FATAL_ERROR "VERSION must define VERSION=<major>.<minor>[.<patch>]")
endif()
set(LYRA_VERSION_MAJOR "${CMAKE_MATCH_2}")
set(LYRA_VERSION_MINOR "${CMAKE_MATCH_3}")
if("${CMAKE_MATCH_5}" STREQUAL "")
    set(LYRA_VERSION_PATCH "0")
else()
    set(LYRA_VERSION_PATCH "${CMAKE_MATCH_5}")
endif()

string(REGEX MATCH "(^|\n)CODENAME=([^\r\n]+)" _codename_match "${LYRA_VERSION_FILE_CONTENT}")
if(NOT _codename_match)
    message(FATAL_ERROR "VERSION must define CODENAME=<codename>")
endif()
set(LYRA_VERSION_CODENAME "${CMAKE_MATCH_2}")

set(LYRA_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/include")
set(LYRA_VERSION_HEADER "${LYRA_GENERATED_INCLUDE_DIR}/lyra/core/Version.hpp")
configure_file("${LYRA_VERSION_TEMPLATE}" "${LYRA_VERSION_HEADER}" @ONLY)

project(Lyra VERSION "${LYRA_VERSION_MAJOR}.${LYRA_VERSION_MINOR}.${LYRA_VERSION_PATCH}"
        LANGUAGES CXX)

option(LYRA_ENABLE_BACKDROP_BLUR
    "Build the in-app Gaussian backdrop blur for widgets and text" ON)
option(LYRA_ENABLE_MACOS_WINDOW_BLUR
    "Build the optional macOS NSVisualEffectView window backdrop" OFF)
option(LYRA_BUILD_LIBRARY "Build the Lyra static library for application embedding" ON)

if(APPLE)
    if(NOT CMAKE_GENERATOR STREQUAL "Xcode" AND
       NOT CMAKE_GENERATOR MATCHES "Ninja")
        message(FATAL_ERROR
            "The macOS Swift/Metal backend requires the Xcode or Ninja generator. "
            "Configure with -G Xcode (or -G Ninja).")
    endif()
    enable_language(OBJCXX)
    enable_language(Swift)
    set(CMAKE_Swift_LANGUAGE_VERSION 5)
elseif(LYRA_ENABLE_MACOS_WINDOW_BLUR)
    message(FATAL_ERROR "macOS window blur options are only supported on macOS")
endif()

if(APPLE)
    set(LYRA_USE_METAL ON)
    find_program(LYRA_XCRUN_EXECUTABLE xcrun)
    if(NOT LYRA_XCRUN_EXECUTABLE)
        message(FATAL_ERROR "The macOS Metal backend requires xcrun from Xcode.")
    endif()
    set(LYRA_METAL_AIR "${CMAKE_CURRENT_BINARY_DIR}/LyraShaders.air")
    set(LYRA_METALLIB "${CMAKE_CURRENT_BINARY_DIR}/LyraShaders.metallib")
    add_custom_command(
        OUTPUT "${LYRA_METAL_AIR}"
        COMMAND "${LYRA_XCRUN_EXECUTABLE}" -sdk macosx metal -c
                "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Lyra.metal"
                -o "${LYRA_METAL_AIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Lyra.metal"
        VERBATIM)
    add_custom_command(
        OUTPUT "${LYRA_METALLIB}"
        COMMAND "${LYRA_XCRUN_EXECUTABLE}" -sdk macosx metallib
                "${LYRA_METAL_AIR}" -o "${LYRA_METALLIB}"
        DEPENDS "${LYRA_METAL_AIR}"
        VERBATIM)
    add_custom_target(lyra_metal_shaders DEPENDS "${LYRA_METALLIB}")
else()
    set(LYRA_USE_METAL OFF)
    find_package(Vulkan REQUIRED)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${LYRA_VERSION_FILE}"
    "${LYRA_VERSION_TEMPLATE}")

# Lyra (Cloudsdale): Metal/Swift on macOS and Vulkan elsewhere.

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
# GLFW supplies native windows and input events on all supported platforms.
find_package(glfw3 CONFIG REQUIRED)
find_package(Freetype REQUIRED)

# Prefer the installed SF Pro font, selecting its Regular face.
# Override this cache variable with a regular/semibold TTF, OTF, or TTC path on
# another machine. The font is referenced in place and is not copied/bundled.
set(LYRA_FONT_FILE "/System/Library/Fonts/SFNS.ttf" CACHE FILEPATH
    "Path to a regular or semibold Lyra UI font")
if(NOT EXISTS "${LYRA_FONT_FILE}")
    message(FATAL_ERROR
        "Font not found: ${LYRA_FONT_FILE}. Configure with -DLYRA_FONT_FILE=/path/to/a/regular-or-semibold-font.ttf")
endif()

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
set(LYRA_LIBRARY_SOURCES
    "${LYRA_VERSION_HEADER}"
    include/lyra/core/API_Portal.hpp
    include/lyra/core/RendererSignal.hpp
    include/lyra/core/Window.hpp
    src/core/Window.cpp
    include/lyra/core/Animation.hpp
    src/core/Animation.cpp
    include/lyra/components/Rectangle.hpp
    src/components/Rectangle.cpp
    include/lyra/core/View.hpp
    src/core/View.cpp
    include/lyra/components/Text.hpp
    src/components/Text.cpp
    include/lyra/components/TextBox.hpp
    src/components/TextBox.cpp
    include/lyra/components/Menu.hpp
    src/components/Menu.cpp
    include/lyra/components/Tab.hpp
    src/components/Tab.cpp
    include/lyra/core/Texture.hpp
    src/core/Texture.cpp
)

set(LYRA_COMMON_SOURCES ${LYRA_LIBRARY_SOURCES} app/main.cpp)

if(LYRA_USE_METAL)
    add_executable(x19 ${LYRA_COMMON_SOURCES}
        include/lyra/core/Renderer.hpp
        include/lyra/renderers/MetalRenderer.hpp
        src/renderers/MetalRenderer.mm
        src/renderers/MetalRenderer.swift
        src/core/ViewLayout.swift)
    add_dependencies(x19 lyra_metal_shaders)
    target_compile_definitions(x19 PRIVATE
        LYRA_USE_METAL=1
        LYRA_METALLIB_PATH="${LYRA_METALLIB}")
    target_link_libraries(x19 PRIVATE
        glfw Freetype::Freetype
        "-framework AppKit"
        "-framework Metal"
        "-framework QuartzCore")
else()
    add_executable(x19 ${LYRA_COMMON_SOURCES}
        include/lyra/renderers/VulkanRenderer.hpp
        src/renderers/VulkanRenderer.cpp)
    target_compile_definitions(x19 PRIVATE LYRA_USE_VULKAN=1)
    target_link_libraries(x19 PRIVATE Vulkan::Vulkan glfw Freetype::Freetype)
endif()

if(LYRA_ENABLE_MACOS_WINDOW_BLUR AND LYRA_USE_METAL)
    target_compile_definitions(x19 PRIVATE LYRA_ENABLE_MACOS_WINDOW_BLUR=1)
endif()
if(LYRA_ENABLE_BACKDROP_BLUR)
    target_compile_definitions(x19 PRIVATE LYRA_ENABLE_BACKDROP_BLUR=1)
endif()

if(LYRA_ENABLE_BACKDROP_BLUR AND NOT LYRA_USE_METAL)
    target_compile_definitions(x19 PRIVATE LYRA_ENABLE_OFFSCREEN_RENDERING=1)
endif()

if(NOT LYRA_USE_METAL)
    find_program(LYRA_GLSLC_EXECUTABLE glslc
        HINTS "${Vulkan_ROOT}/bin" "$ENV{VULKAN_SDK}/bin")
    if(NOT LYRA_GLSLC_EXECUTABLE)
        message(FATAL_ERROR
            "Vulkan rendering requires glslc from the Vulkan SDK. Set Vulkan_ROOT or VULKAN_SDK.")
    endif()

    set(LYRA_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/Shaders")
    file(MAKE_DIRECTORY "${LYRA_SHADER_OUTPUT_DIR}")
    file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/"
         DESTINATION "${LYRA_SHADER_OUTPUT_DIR}")
    set(LYRA_VULKAN_SHADERS textured.vert textured.frag)
    if(LYRA_ENABLE_BACKDROP_BLUR)
        list(APPEND LYRA_VULKAN_SHADERS backdrop_blur.vert backdrop_blur.frag)
    endif()
    set(LYRA_VULKAN_SHADER_OUTPUTS)
    foreach(shader ${LYRA_VULKAN_SHADERS})
        set(shader_output "${LYRA_SHADER_OUTPUT_DIR}/${shader}.spv")
        add_custom_command(
            OUTPUT "${shader_output}"
            COMMAND "${LYRA_GLSLC_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${shader}"
                    -o "${shader_output}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${shader}"
            VERBATIM
        )
        list(APPEND LYRA_VULKAN_SHADER_OUTPUTS "${shader_output}")
    endforeach()
    add_custom_target(lyra_vulkan_shaders DEPENDS ${LYRA_VULKAN_SHADER_OUTPUTS})
    add_dependencies(x19 lyra_vulkan_shaders)
endif()

target_include_directories(x19 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${LYRA_GENERATED_INCLUDE_DIR})

if(NOT LYRA_USE_METAL)
    target_compile_definitions(x19 PRIVATE
        SHADER_PATH="${LYRA_SHADER_OUTPUT_DIR}")
endif()

# Assets directory (PPM P6 textures loaded at runtime from here).
target_compile_definitions(x19 PRIVATE
    ASSET_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Assets"
)

target_compile_definitions(x19 PRIVATE
    FONT_PATH="${LYRA_FONT_FILE}"
)

# ---------------------------------------------------------------------------
# Embeddable static library
# ---------------------------------------------------------------------------
if(LYRA_BUILD_LIBRARY)
    if(LYRA_USE_METAL)
        add_library(LyraLibrary STATIC ${LYRA_LIBRARY_SOURCES}
            include/lyra/core/Renderer.hpp
            include/lyra/renderers/MetalRenderer.hpp
            src/renderers/MetalRenderer.mm
            src/renderers/MetalRenderer.swift
            src/core/ViewLayout.swift)
        add_dependencies(LyraLibrary lyra_metal_shaders)
        target_compile_definitions(LyraLibrary PUBLIC LYRA_USE_METAL=1)
        target_compile_definitions(LyraLibrary PRIVATE
            LYRA_METALLIB_PATH="${CMAKE_INSTALL_PREFIX}/share/LyraShaders.metallib")
        target_link_libraries(LyraLibrary PUBLIC glfw Freetype::Freetype
            "-framework AppKit"
            "-framework Metal"
            "-framework QuartzCore")
    else()
        add_library(LyraLibrary STATIC ${LYRA_LIBRARY_SOURCES}
            include/lyra/core/Renderer.hpp
            include/lyra/renderers/VulkanRenderer.hpp
            src/renderers/VulkanRenderer.cpp)
        target_compile_definitions(LyraLibrary PUBLIC LYRA_USE_VULKAN=1)
        target_link_libraries(LyraLibrary PUBLIC Vulkan::Vulkan glfw Freetype::Freetype)
    endif()

    if(LYRA_ENABLE_MACOS_WINDOW_BLUR AND LYRA_USE_METAL)
        target_compile_definitions(LyraLibrary PRIVATE LYRA_ENABLE_MACOS_WINDOW_BLUR=1)
    endif()
    if(LYRA_ENABLE_BACKDROP_BLUR)
        target_compile_definitions(LyraLibrary PRIVATE LYRA_ENABLE_BACKDROP_BLUR=1)
        if(NOT LYRA_USE_METAL)
            target_compile_definitions(LyraLibrary PRIVATE LYRA_ENABLE_OFFSCREEN_RENDERING=1)
        endif()
    endif()
    if(NOT LYRA_USE_METAL)
        add_dependencies(LyraLibrary lyra_vulkan_shaders)
    endif()

    target_include_directories(LyraLibrary PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${LYRA_GENERATED_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:include>)
    target_compile_definitions(LyraLibrary PRIVATE FONT_PATH="${LYRA_FONT_FILE}")
    set_target_properties(LyraLibrary PROPERTIES
        OUTPUT_NAME Lyra
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_INSTALL_PREFIX}/lib"
        ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_INSTALL_PREFIX}/lib"
        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_INSTALL_PREFIX}/lib"
        ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_INSTALL_PREFIX}/lib"
        ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_INSTALL_PREFIX}/lib"
        Swift_MODULE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/SwiftModules/$<CONFIG>"
        XCODE_ATTRIBUTE_PRODUCT_MODULE_NAME "LyraMetalBackend")

    install(TARGETS LyraLibrary ARCHIVE DESTINATION lib)
    install(DIRECTORY include/ DESTINATION include
            PATTERN ".DS_Store" EXCLUDE
            PATTERN "*.in" EXCLUDE)
    install(FILES "${LYRA_VERSION_HEADER}" DESTINATION include/lyra/core)
    install(FILES packaging/swift/README.md DESTINATION .)
    install(FILES LICENSE DESTINATION .)
    if(LYRA_USE_METAL)
        install(FILES "${LYRA_METALLIB}" DESTINATION share
                RENAME LyraShaders.metallib)
    endif()
endif()

# Keep build artifacts inside the project (under build/).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

include(CTest)
if(BUILD_TESTING)
    add_executable(text_atlas_test
        "${LYRA_VERSION_HEADER}"
        src/components/Text.cpp
        tests/TextAtlasTest.cpp
    )
    target_include_directories(text_atlas_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${LYRA_GENERATED_INCLUDE_DIR})
    target_link_libraries(text_atlas_test PRIVATE Freetype::Freetype)
    target_compile_definitions(text_atlas_test PRIVATE
        TEST_FONT_PATH="${LYRA_FONT_FILE}"
    )
    add_test(NAME text_atlas_smoke COMMAND text_atlas_test)

    if(NOT APPLE)
        add_executable(mouse_dispatch_test
            "${LYRA_VERSION_HEADER}"
            src/core/Animation.cpp
            src/renderers/VulkanRenderer.cpp
            src/core/Texture.cpp
            src/components/Menu.cpp
            src/components/Text.cpp
            src/components/TextBox.cpp
            src/components/Rectangle.cpp
            tests/MouseDispatchTest.cpp
        )
        target_include_directories(mouse_dispatch_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${LYRA_GENERATED_INCLUDE_DIR})
        target_compile_definitions(mouse_dispatch_test PRIVATE LYRA_USE_VULKAN=1)
        target_link_libraries(mouse_dispatch_test PRIVATE
            Vulkan::Vulkan glfw Freetype::Freetype)
        add_test(NAME mouse_dispatch COMMAND mouse_dispatch_test)
    endif()

    add_executable(animation_test
        "${LYRA_VERSION_HEADER}"
        src/core/Animation.cpp
        tests/AnimationTest.cpp
    )
    target_include_directories(animation_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${LYRA_GENERATED_INCLUDE_DIR})
    add_test(NAME animation_presets COMMAND animation_test)

    add_executable(textbox_test
        src/components/Rectangle.cpp
        src/components/TextBox.cpp
        include/lyra/components/TextBox.hpp
        src/core/Animation.cpp
        tests/TextBoxTest.cpp
    )
    target_include_directories(textbox_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME textbox COMMAND textbox_test)

    add_executable(menu_test
        src/components/Menu.cpp
        include/lyra/components/Menu.hpp
        src/components/Rectangle.cpp
        src/components/Text.cpp
        src/core/Animation.cpp
        tests/MenuTest.cpp
    )
    target_include_directories(menu_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(menu_test PRIVATE Freetype::Freetype)
    add_test(NAME menu COMMAND menu_test)

    add_executable(tab_test
        src/components/Tab.cpp
        src/components/Rectangle.cpp
        src/core/Animation.cpp
        tests/TabTest.cpp
    )
    target_include_directories(tab_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME tab COMMAND tab_test)

    add_executable(menu_input_test
        src/core/Animation.cpp
        src/components/Menu.cpp
        src/components/Tab.cpp
        src/components/Rectangle.cpp
        src/components/Text.cpp
        src/components/TextBox.cpp
        src/core/Texture.cpp
        tests/MenuInputTest.cpp
    )
    target_include_directories(menu_input_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${LYRA_GENERATED_INCLUDE_DIR})
    target_link_libraries(menu_input_test PRIVATE glfw Freetype::Freetype)
    if(APPLE)
        target_sources(menu_input_test PRIVATE
            src/renderers/MetalRenderer.mm
            src/renderers/MetalRenderer.swift)
        target_compile_definitions(menu_input_test PRIVATE LYRA_USE_METAL=1)
        target_link_libraries(menu_input_test PRIVATE
            "-framework AppKit" "-framework Metal" "-framework QuartzCore")
    else()
        target_sources(menu_input_test PRIVATE src/renderers/VulkanRenderer.cpp)
        target_compile_definitions(menu_input_test PRIVATE LYRA_USE_VULKAN=1)
        target_link_libraries(menu_input_test PRIVATE Vulkan::Vulkan)
    endif()
    add_test(NAME menu_input COMMAND menu_input_test)

    add_executable(view_layout_test
        src/core/Animation.cpp
        src/components/Rectangle.cpp
        src/core/View.cpp
        tests/ViewLayoutTest.cpp
    )
    target_include_directories(view_layout_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    if(APPLE)
        target_sources(view_layout_test PRIVATE src/core/ViewLayout.swift)
        target_compile_definitions(view_layout_test PRIVATE LYRA_USE_METAL=1)
    endif()
    add_test(NAME view_layout COMMAND view_layout_test)

    add_executable(window_test
        src/core/Window.cpp
        tests/WindowTest.cpp
    )
    target_include_directories(window_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(window_test PRIVATE glfw)
    add_test(NAME window COMMAND window_test)

    add_executable(texture_test
        src/core/Texture.cpp
        tests/TextureTest.cpp
    )
    target_include_directories(texture_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME texture COMMAND texture_test)
endif()
