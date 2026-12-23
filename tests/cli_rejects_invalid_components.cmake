if(NOT DEFINED CLI)
    message(FATAL_ERROR "CLI executable path is required.")
endif()

set(valid_components 0.5 0.5 0.5 0.5)
foreach(component_index RANGE 0 3)
    foreach(invalid_component IN ITEMS nan inf -inf -0.01 1.01)
        set(components ${valid_components})
        list(REMOVE_AT components ${component_index})
        list(INSERT components ${component_index} "${invalid_component}")

        execute_process(
            COMMAND "${CLI}" --apply "Simple Inversion" ${components}
            RESULT_VARIABLE result
            OUTPUT_VARIABLE output
            ERROR_VARIABLE error
        )
        if(NOT "${result}" STREQUAL "1")
            message(FATAL_ERROR
                "CLI should reject component ${component_index} value '${invalid_component}'; "
                "exit=${result}, output='${output}', error='${error}'."
            )
        endif()
    endforeach()
endforeach()

execute_process(
    COMMAND "${CLI}" --apply "Simple Inversion" 0 1 0 1
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
)
if(NOT "${result}" STREQUAL "0")
    message(FATAL_ERROR
        "CLI should accept normalized boundary values; exit=${result}, "
        "output='${output}', error='${error}'."
    )
endif()
