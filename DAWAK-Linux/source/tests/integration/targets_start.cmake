# Runs one of the executables in a clean directory and checks two things: it
# exits 0, and it wrote the log line that says it started. A target that does
# not start is a failing test, not a warning.
file(MAKE_DIRECTORY "${WORKDIR}")

# ARGS is optional; dawak_gui needs --screenshot to exit on its own.
set(run_args)
if(DEFINED ARGS AND NOT ARGS STREQUAL "")
    list(APPEND run_args "${ARGS}")
endif()
execute_process(COMMAND "${EXE}" ${run_args} WORKING_DIRECTORY "${WORKDIR}" RESULT_VARIABLE rc TIMEOUT 60)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${LOGNAME} exited with ${rc}")
endif()

set(log "${WORKDIR}/${LOGNAME}.log")
if(NOT EXISTS "${log}")
    message(FATAL_ERROR "${LOGNAME} wrote no log at ${log}")
endif()

file(READ "${log}" content)
string(FIND "${content}" "${LOGNAME} started" position)
if(position EQUAL -1)
    message(FATAL_ERROR "the log does not say ${LOGNAME} started: ${content}")
endif()

message(STATUS "${LOGNAME} started and exited cleanly")
