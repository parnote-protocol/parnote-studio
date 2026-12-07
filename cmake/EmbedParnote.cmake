# Generate parnote_embed.h containing embedded bytes of assets/skills/parnote/SKILL.md.
#
#   cmake -DSRC=FILE -DOUT=FILE -P EmbedParnote.cmake

file(READ "${SRC}" HEX_DATA HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " BYTE_LIST "${HEX_DATA}")
set(text "#pragma once\n\nstatic u8 const parnoteskillbytes[] = {\n    ${BYTE_LIST}\n};\n")

set(old "")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()
