if(NOT DEFINED CLI OR NOT DEFINED COMPONENT)
    message(FATAL_ERROR "CLI and COMPONENT are required.")
endif()

execute_process(
    COMMAND "${CLI}" --apply "Simple Inversion" "${COMPONENT}" 0 0
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
)

if(result EQUAL 0)
    message(FATAL_ERROR "The CLI accepted invalid component '${COMPONENT}'.")
endif()
if(NOT error MATCHES "Color components must be finite values in the range 0\\.\\.1\\.")
    message(FATAL_ERROR "The CLI did not report the expected component validation error: ${error}")
endif()
string(TOLOWER "${output}" output_lower)
if(output_lower MATCHES "nan|inf")
    message(FATAL_ERROR "The CLI emitted a non-finite result: ${output}")
endif()
