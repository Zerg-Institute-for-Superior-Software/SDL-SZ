# Writes some functions of a source file to another file, for tests of files that can't be compiled as a whole.
#
# cmake -DINPUT=<file> -DOUTPUT=<file> -DFUNCTIONS=<name>,<name>,... -P extract_functions.cmake
file(READ "${INPUT}" source)
string(REPLACE "," ";" FUNCTIONS "${FUNCTIONS}")

set(result "/* From ${INPUT} */\n")
foreach(name IN LISTS FUNCTIONS)
    if(NOT "${source}" MATCHES "\n([^\n]*[ *]${name}\\([^\n]*\\)\n{\n)")
        message(FATAL_ERROR "There is no function ${name} in ${INPUT}")
    endif()
    string(FIND "${source}" "${CMAKE_MATCH_1}" start)
    string(SUBSTRING "${source}" ${start} -1 rest)
    string(FIND "${rest}" "\n}\n" length)
    math(EXPR length "${length} + 3")
    string(SUBSTRING "${rest}" 0 ${length} function)
    string(APPEND result "\n${function}")
endforeach()
file(WRITE "${OUTPUT}" "${result}")
