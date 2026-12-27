if(NOT DEFINED BASE OR NOT DEFINED SRC OR NOT DEFINED OUT)
    message(FATAL_ERROR "write-version.cmake needs BASE, SRC, and OUT")
endif()

# The full version is <project version>-<UTC build time YYYY.MMDD.hhmm>.
string(TIMESTAMP _stamp "%Y.%m%d.%H%M" UTC)

set(_text "#pragma once\n\n#define POINT_COLLECTOR_VERSION \"${BASE}-${_stamp}\"\n")
set(_old "")
if(EXISTS "${OUT}")
    file(READ "${OUT}" _old)
endif()
# Rewrite only when the text changes, so an unchanged version does not rebuild main.cpp.
if(NOT _old STREQUAL _text)
    file(WRITE "${OUT}" "${_text}")
endif()
