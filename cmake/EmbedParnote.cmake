# Generate parnote_embed.h: the bytes of Parnote Studio's own embedded
# assets (the parnote skill and the Parnote Help pages), each as a
# static u8 array, kept apart from upstream's #embed lists in help.cpp.
#
#   cmake -DNAMES=a|b -DSRCS=FILE_A|FILE_B -DOUT=FILE -P EmbedParnote.cmake
#
# NAMES and SRCS are parallel lists separated by '|' (a ';' would split
# the -D argument). The header is written only when it changes, so an
# unchanged asset rebuilds nothing.

string(REPLACE "|" ";" names "${NAMES}")
string(REPLACE "|" ";" srcs "${SRCS}")
list(LENGTH names nnames)
list(LENGTH srcs nsrcs)
if(NOT nnames EQUAL nsrcs OR nnames EQUAL 0)
  message(FATAL_ERROR "EmbedParnote: NAMES and SRCS must be non-empty and the same length")
endif()

set(text "#pragma once\n\n#define PARNOTE_EMBED 1\n")
math(EXPR last "${nnames} - 1")
foreach(i RANGE ${last})
  list(GET names ${i} name)
  list(GET srcs ${i} src)
  file(READ "${src}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " bytes "${hex}")
  string(APPEND text "\nstatic u8 const ${name}[] = {\n    ${bytes}\n};\n")
endforeach()

set(old "")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()
