cmake_minimum_required(VERSION 3.20)

project(DeadlineLab VERSION 2.0.0 LANGUAGES CXX)

include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(DEADLINELAB_NATIVE_DEFAULT ON)
set(DEADLINELAB_WASM_DEFAULT OFF)
if(EMSCRIPTEN)
    set(DEADLINELAB_NATIVE_DEFAULT OFF)
    set(DEADLINELAB_WASM_DEFAULT ON)
endif()

option(DEADLINELAB_BUILD_NATIVE_TOOLS
       "Build the native CLI, experiment runner, and native tests"
       ${DEADLINELAB_NATIVE_DEFAULT})
option(DEADLINELAB_BUILD_WASM
       "Build the Emscripten WebAssembly module"
       ${DEADLINELAB_WASM_DEFAULT})
set(DEADLINELAB_WASM_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/wasm" CACHE PATH
    "Directory for deadlinelab.js and deadlinelab.wasm")

if(DEADLINELAB_BUILD_WASM AND NOT EMSCRIPTEN)
    message(FATAL_ERROR
        "DEADLINELAB_BUILD_WASM requires Emscripten 5.0.1. Configure with: "
        "emcmake cmake -S . -B build-wasm "
        "-DDEADLINELAB_BUILD_WASM=ON")
endif()

if(DEADLINELAB_BUILD_NATIVE_TOOLS)
    find_package(Python3 3.9 COMPONENTS Interpreter QUIET)
endif()

set(DEADLINELAB_PLOTTING_AVAILABLE FALSE)
if(Python3_Interpreter_FOUND)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -c "import matplotlib"
        RESULT_VARIABLE DEADLINELAB_MATPLOTLIB_STATUS
        OUTPUT_QUIET
        ERROR_QUIET
    )
    if(DEADLINELAB_MATPLOTLIB_STATUS EQUAL 0)
        set(DEADLINELAB_PLOTTING_AVAILABLE TRUE)
    endif()
endif()

function(deadlinelab_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
    endif()
endfunction()

set(DEADLINELAB_ENGINE_SOURCES
    src/analysis.cpp
    src/priority_inversion.cpp
    src/scheduler.cpp
    src/types.cpp
)

add_library(deadlinelab_core ${DEADLINELAB_ENGINE_SOURCES})
if(DEADLINELAB_BUILD_NATIVE_TOOLS)
    target_sources(deadlinelab_core PRIVATE src/io.cpp)
endif()
add_library(DeadlineLab::core ALIAS deadlinelab_core)
target_include_directories(deadlinelab_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(deadlinelab_core PUBLIC cxx_std_20)
set_target_properties(deadlinelab_core PROPERTIES
    CXX_EXTENSIONS OFF
    EXPORT_NAME core
)
deadlinelab_enable_warnings(deadlinelab_core)

if(DEADLINELAB_BUILD_NATIVE_TOOLS)
    add_executable(deadlinelab
        src/analysis_report.cpp
        src/cli.cpp
    )
    target_link_libraries(deadlinelab PRIVATE deadlinelab_core)
    target_compile_definitions(deadlinelab PRIVATE
        DEADLINELAB_VERSION="${PROJECT_VERSION}"
    )
    set_target_properties(deadlinelab PROPERTIES CXX_EXTENSIONS OFF)
    deadlinelab_enable_warnings(deadlinelab)

    add_executable(deadlinelab_experiments src/experiments.cpp)
    target_link_libraries(deadlinelab_experiments PRIVATE deadlinelab_core)
    set_target_properties(deadlinelab_experiments PROPERTIES CXX_EXTENSIONS OFF)
    deadlinelab_enable_warnings(deadlinelab_experiments)

    set(DEADLINELAB_RESULTS_DIR "${PROJECT_SOURCE_DIR}/results")
    set(DEADLINELAB_FIGURES_DIR "${DEADLINELAB_RESULTS_DIR}/figures")

    add_custom_target(generate_experiments
        COMMAND ${CMAKE_COMMAND} -E make_directory "${DEADLINELAB_RESULTS_DIR}"
        COMMAND $<TARGET_FILE:deadlinelab_experiments>
                --output "${DEADLINELAB_RESULTS_DIR}"
                --sets 200
                --seed 20260811
        DEPENDS deadlinelab_experiments
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMENT "Generating deterministic DeadlineLab experiment data"
        VERBATIM
    )

    if(DEADLINELAB_PLOTTING_AVAILABLE)
        add_custom_target(charts
            COMMAND ${CMAKE_COMMAND} -E make_directory "${DEADLINELAB_FIGURES_DIR}"
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/plot_results.py"
                    --input-dir "${DEADLINELAB_RESULTS_DIR}"
                    --output-dir "${DEADLINELAB_FIGURES_DIR}"
            DEPENDS generate_experiments
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            COMMENT "Rendering all DeadlineLab charts"
            VERBATIM
        )
    else()
        if(Python3_Interpreter_FOUND)
            set(DEADLINELAB_PYTHON_HINT "${Python3_EXECUTABLE}")
        else()
            set(DEADLINELAB_PYTHON_HINT "python3")
        endif()
        add_custom_target(charts
            COMMAND ${CMAKE_COMMAND} -E echo
                    "DeadlineLab charts require Python 3.12+ and the pinned rendering stack."
            COMMAND ${CMAKE_COMMAND} -E echo
                    "Install with: ${DEADLINELAB_PYTHON_HINT} -m pip install -r ${PROJECT_SOURCE_DIR}/requirements.txt"
            COMMAND ${CMAKE_COMMAND} -E false
            COMMENT "Matplotlib is unavailable; printing the required setup command"
            VERBATIM
        )
        message(STATUS
            "Matplotlib was not found. The charts target remains available and "
            "will print the exact dependency-install command.")
    endif()
endif()

if(DEADLINELAB_BUILD_WASM)
    target_compile_options(deadlinelab_core PRIVATE -O3 -flto -fexceptions)
    add_executable(deadlinelab_wasm
        src/analysis_report.cpp
        src/wasm_bindings.cpp
    )
    target_link_libraries(deadlinelab_wasm PRIVATE deadlinelab_core)
    target_compile_definitions(deadlinelab_wasm PRIVATE
        DEADLINELAB_VERSION="${PROJECT_VERSION}"
    )
    target_compile_options(deadlinelab_wasm PRIVATE -O3 -flto -fexceptions)
    target_link_options(deadlinelab_wasm PRIVATE
        -O3
        -flto
        -fexceptions
        --bind
        "-sMODULARIZE=1"
        "-sEXPORT_ES6=1"
        "-sEXPORT_NAME=createDeadlineLabModule"
        "-sENVIRONMENT=worker"
        "-sFILESYSTEM=0"
        "-sALLOW_MEMORY_GROWTH=1"
        "-sASSERTIONS=0"
        "-sEXIT_RUNTIME=0"
    )
    set_target_properties(deadlinelab_wasm PROPERTIES
        CXX_EXTENSIONS OFF
        OUTPUT_NAME deadlinelab
        SUFFIX ".js"
        RUNTIME_OUTPUT_DIRECTORY "${DEADLINELAB_WASM_OUTPUT_DIR}"
    )
    deadlinelab_enable_warnings(deadlinelab_wasm)
endif()

if(BUILD_TESTING AND DEADLINELAB_BUILD_NATIVE_TOOLS)
    add_executable(deadlinelab_tests tests/test_main.cpp)
    target_link_libraries(deadlinelab_tests PRIVATE deadlinelab_core)
    deadlinelab_enable_warnings(deadlinelab_tests)
    add_test(NAME unit COMMAND deadlinelab_tests)

    add_test(NAME cli_smoke
        COMMAND deadlinelab
            --input "${PROJECT_SOURCE_DIR}/examples/single_task.csv"
            --policy rm
            --horizon 20
            --trace "${CMAKE_CURRENT_BINARY_DIR}/smoke_trace.csv"
            --summary "${CMAKE_CURRENT_BINARY_DIR}/smoke_summary.json"
    )

    add_test(NAME analyze_smoke
        COMMAND deadlinelab analyze
            --input "${PROJECT_SOURCE_DIR}/examples/single_task.csv"
            --policy rm
    )

    add_test(NAME experiment_cli
        COMMAND "${CMAKE_COMMAND}"
            "-DEXPERIMENT_BINARY=$<TARGET_FILE:deadlinelab_experiments>"
            "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/experiment-cli-test"
            "-DEXPECTED_RESULTS_DIR=${PROJECT_SOURCE_DIR}/results"
            -P "${PROJECT_SOURCE_DIR}/tests/test_experiments.cmake"
    )

    if(Python3_Interpreter_FOUND)
        add_test(NAME cli_integration
            COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/test_cli.py"
                --binary "$<TARGET_FILE:deadlinelab>"
        )
    endif()

    if(DEADLINELAB_PLOTTING_AVAILABLE)
        add_test(NAME figure_pipeline
            COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/test_figures.py"
                --source-root "${PROJECT_SOURCE_DIR}"
        )
    endif()
endif()

if(DEADLINELAB_BUILD_NATIVE_TOOLS AND NOT EMSCRIPTEN)
    install(TARGETS deadlinelab_core deadlinelab
        EXPORT DeadlineLabTargets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT DeadlineLabTargets
        FILE DeadlineLabTargets.cmake
        NAMESPACE DeadlineLab::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/DeadlineLab
    )

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/DeadlineLabConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/DeadlineLabConfig.cmake"
        "include(\"\${CMAKE_CURRENT_LIST_DIR}/DeadlineLabTargets.cmake\")\n")
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/DeadlineLabConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/DeadlineLabConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/DeadlineLab
    )

    set(CPACK_PACKAGE_NAME "DeadlineLab")
    set(CPACK_PACKAGE_VENDOR "DeadlineLab")
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    set(CPACK_PACKAGE_FILE_NAME
        "deadlinelab-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_GENERATOR "TGZ;ZIP")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
    include(CPack)
endif()
