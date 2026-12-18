# Development only: cross-compile the Windows build from Linux with mingw-w64.
# Not the product toolchain. See README.md, "Development builds on Linux".
# Set MINGW_ROOT to the extracted mingw-w64 prefix and DAWAK_QT_MINGW to Qt's
# win64_mingw81 directory, or pass them with -D.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT MINGW_ROOT)
  set(MINGW_ROOT /opt/mingw-w64/usr)
endif()
if(NOT DAWAK_QT_MINGW)
  set(DAWAK_QT_MINGW /opt/Qt/5.15.2/mingw81_64)
endif()

set(CMAKE_C_COMPILER   ${MINGW_ROOT}/bin/x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER ${MINGW_ROOT}/bin/x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER  ${MINGW_ROOT}/bin/x86_64-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH ${DAWAK_QT_MINGW} ${MINGW_ROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
