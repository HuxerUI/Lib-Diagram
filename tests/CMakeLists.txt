cmake_minimum_required(VERSION 3.20)
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(diagram_tests LANGUAGES CXX)
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS static testing HINTS "${HUXERUI_HOME}" "$ENV{HUXERUI_HOME}" NO_CMAKE_FIND_ROOT_PATH)
    add_subdirectory(.. lib_diagram)
    enable_testing()
elseif (NOT TARGET HuxerUI::testing)
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS static testing HINTS "${HUXERUI_HOME}" "$ENV{HUXERUI_HOME}" NO_CMAKE_FIND_ROOT_PATH)
endif ()

add_executable(diagram_tests diagram_tests.cpp ../examples/preview/src/preview.cpp)
target_include_directories(diagram_tests PRIVATE ../examples/preview/src)
target_link_libraries(diagram_tests PRIVATE HuxerUI::Diagram HuxerUI::testing HuxerUI::huxerui_static)
target_compile_features(diagram_tests PRIVATE cxx_std_20)
target_compile_options(diagram_tests PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
huxerui_add_resources(diagram_tests ROOT ../examples/preview/resources NAMESPACE app)
huxerui_enable_codegen(diagram_tests)
if (EMSCRIPTEN)
    target_compile_definitions(diagram_tests PRIVATE PREVIEW_RESOURCES="")
    target_link_options(diagram_tests PRIVATE "-sALLOW_MEMORY_GROWTH=1" "-sMODULARIZE=1" "-sEXPORT_ES6=1"
            "-sEXPORTED_FUNCTIONS=['_main']")
    set_target_properties(diagram_tests PROPERTIES SUFFIX ".mjs")
    find_program(DIAGRAM_NODE node NO_CMAKE_FIND_ROOT_PATH)
    find_program(DIAGRAM_BROWSER NAMES "Google Chrome" chromium chromium-browser google-chrome chrome msedge
            HINTS "$ENV{ProgramFiles}/Google/Chrome/Application"
                  "C:/Program Files (x86)/Microsoft/Edge/Application"
                  "/Applications/Google Chrome.app/Contents/MacOS"
            NO_CMAKE_FIND_ROOT_PATH)
    if (DIAGRAM_NODE AND DIAGRAM_BROWSER)
        add_test(NAME diagram_web COMMAND "${DIAGRAM_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/web_runner.mjs"
                "$<TARGET_FILE:diagram_tests>" "${DIAGRAM_BROWSER}")
    endif ()
elseif (ANDROID OR IOS)
    target_compile_definitions(diagram_tests PRIVATE PREVIEW_RESOURCES="diagram_tests.resources")
else ()
    target_compile_definitions(diagram_tests PRIVATE PREVIEW_RESOURCES="$<TARGET_PROPERTY:diagram_tests,HUXERUI_RESOURCE_PACKAGE>")
    add_test(NAME diagram_tests COMMAND diagram_tests)
endif ()
