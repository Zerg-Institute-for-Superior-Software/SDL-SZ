# Writes the text of a shader that is stored as an array of bytes to a file.
#
# cmake -DINPUT=<header> -DOUTPUT=<file> -P extract_shader.cmake
file(READ "${INPUT}" text)
string(REGEX REPLACE "^[^{]*{|}.*$" "" text "${text}")
string(REGEX REPLACE "[ ,\r\n]" "" text "${text}")
string(REPLACE "0x" "@" text "${text}")
foreach(code RANGE 1 126)
    math(EXPR hex "${code}" OUTPUT_FORMAT HEXADECIMAL)
    string(REGEX REPLACE "^0x(.)$" "0x0\\1" hex "${hex}")
    string(REPLACE "0x" "@" hex "${hex}")
    string(ASCII ${code} character)
    string(REPLACE "${hex}" "${character}" text "${text}")
endforeach()
file(WRITE "${OUTPUT}" "${text}")
