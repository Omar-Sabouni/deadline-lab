cmake_minimum_required(VERSION 3.20)

foreach(required_variable IN ITEMS EXPERIMENT_BINARY TEST_ROOT EXPECTED_RESULTS_DIR)
    if(NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
        message(FATAL_ERROR "${required_variable} must be provided")
    endif()
endforeach()

function(expect_success label)
    execute_process(
        COMMAND "${EXPERIMENT_BINARY}" ${ARGN}
        RESULT_VARIABLE status
        OUTPUT_VARIABLE standard_output
        ERROR_VARIABLE standard_error
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${label}: expected success, got ${status}\n"
            "stdout:\n${standard_output}\nstderr:\n${standard_error}")
    endif()
endfunction()

function(expect_failure label)
    execute_process(
        COMMAND "${EXPERIMENT_BINARY}" ${ARGN}
        RESULT_VARIABLE status
        OUTPUT_VARIABLE standard_output
        ERROR_VARIABLE standard_error
    )
    if(status EQUAL 0)
        message(FATAL_ERROR
            "${label}: expected failure\nstdout:\n${standard_output}")
    endif()
    if(NOT standard_error MATCHES "^error: ")
        message(FATAL_ERROR
            "${label}: missing diagnostic prefix\nstderr:\n${standard_error}")
    endif()
endfunction()

file(REMOVE_RECURSE "${TEST_ROOT}")
file(MAKE_DIRECTORY "${TEST_ROOT}")

execute_process(
    COMMAND "${EXPERIMENT_BINARY}" --help
    RESULT_VARIABLE help_status
    OUTPUT_VARIABLE help_output
    ERROR_VARIABLE help_error
)
if(NOT help_status EQUAL 0 OR
   NOT help_output MATCHES "--output DIR.*--sets N.*--seed N")
    message(FATAL_ERROR
        "help contract failed\nstdout:\n${help_output}\nstderr:\n${help_error}")
endif()

set(generated "${TEST_ROOT}/generated")
expect_success("default reproducible run"
    --output "${generated}" --sets 200 --seed 20260811)

set(expected_files
    above_liu_layland_bound.csv
    above_liu_layland_bound_result.csv
    experiment_summary.json
    priority_inversion.csv
    response_agreement.txt
    response_times.csv
    schedulability.csv
    schedule_trace.csv
    summary.json
)
foreach(filename IN LISTS expected_files)
    set(actual "${generated}/${filename}")
    set(expected "${EXPECTED_RESULTS_DIR}/${filename}")
    if(NOT EXISTS "${actual}")
        message(FATAL_ERROR "experiment did not create ${filename}")
    endif()
    if(NOT WIN32)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E compare_files "${actual}" "${expected}"
            RESULT_VARIABLE comparison_status
        )
        if(NOT comparison_status EQUAL 0)
            message(FATAL_ERROR
                "${filename} differs from the checked-in fixed-seed result")
        endif()
    endif()
endforeach()

# The pinned Linux lane owns byte-level numerical reproducibility. Windows may
# legitimately differ in libm rounding, so verify the same public schemas and
# stable logical outcomes there without weakening the canonical Linux check.
if(WIN32)
    function(expect_header filename expected_header)
        file(STRINGS "${generated}/${filename}" actual_header LIMIT_COUNT 1)
        if(NOT actual_header STREQUAL expected_header)
            message(FATAL_ERROR
                "${filename}: unexpected header '${actual_header}'")
        endif()
    endfunction()

    expect_header(above_liu_layland_bound.csv
        "name,C,T,D,offset,priority")
    expect_header(above_liu_layland_bound_result.csv
        "utilization,liu_layland_bound,rta_schedulable,simulation_misses")
    expect_header(priority_inversion.csv
        "mode,start,end,actor,state,blocking_time")
    expect_header(response_times.csv
        "task_set,task,predicted_response,simulated_response,deadline")
    expect_header(schedulability.csv
        "target_utilization,mean_realized_utilization,rm_schedulable_fraction,edf_schedulable_fraction,sample_count")
    expect_header(schedule_trace.csv
        "time,event,task_name,job_number,release_time,absolute_deadline,remaining_time,detail")

    file(READ "${generated}/experiment_summary.json" experiment_summary)
    if(NOT experiment_summary MATCHES
       "\"seed\"[ \t\r\n]*:[ \t]*20260811" OR
       NOT experiment_summary MATCHES
       "\"sets_per_utilization_level\"[ \t\r\n]*:[ \t]*200" OR
       NOT experiment_summary MATCHES
       "\"response_time_exact_agreements\"[ \t\r\n]*:[ \t]*24")
        message(FATAL_ERROR
            "experiment_summary.json lacks the fixed-seed logical invariants")
    endif()

    file(READ "${generated}/summary.json" schedule_summary)
    if(NOT schedule_summary MATCHES "\"policy\"[ \t\r\n]*:[ \t]*\"RM\"" OR
       NOT schedule_summary MATCHES "\"horizon\"[ \t\r\n]*:[ \t]*200" OR
       NOT schedule_summary MATCHES
       "\"deadline_misses\"[ \t\r\n]*:[ \t]*0")
        message(FATAL_ERROR
            "summary.json lacks the canonical schedule invariants")
    endif()

    file(READ "${generated}/response_agreement.txt" response_agreement)
    string(STRIP "${response_agreement}" response_agreement)
    if(NOT response_agreement STREQUAL "24/24")
        message(FATAL_ERROR
            "response agreement changed: '${response_agreement}'")
    endif()
endif()

set(max_seed_output "${TEST_ROOT}/max-seed")
expect_success("maximum uint64 seed"
    --output "${max_seed_output}" --sets 1 --seed 18446744073709551615)

expect_failure("zero set count" --sets 0)
expect_failure("negative set count" --sets -1)
expect_failure("signed set count" --sets +1)
expect_failure("set-count suffix" --sets 12tasks)
expect_failure("set-count whitespace" --sets " 12")
expect_failure("out-of-range set count" --sets 18446744073709551616)
expect_failure("seed suffix" --seed 7seed)
expect_failure("negative seed" --seed -1)
expect_failure("out-of-range seed" --seed 18446744073709551616)
expect_failure("missing set count" --sets)
expect_failure("unknown option" --unknown)

if(EXISTS "/dev/full")
    set(full_device_output "${TEST_ROOT}/full-device")
    file(MAKE_DIRECTORY "${full_device_output}")
    file(CREATE_LINK "/dev/full" "${full_device_output}/schedulability.csv"
        SYMBOLIC RESULT full_device_link_status)
    if(full_device_link_status STREQUAL "0")
        expect_failure("buffered write failure"
            --output "${full_device_output}" --sets 1 --seed 0)
    endif()
endif()

message(STATUS "Experiment CLI integration scenarios passed")
