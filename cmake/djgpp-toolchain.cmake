# Cross-compile for MS-DOS with DJGPP (i586-pc-msdosdjgpp).
#
# The compiler is looked up in $DJGPP_PREFIX/bin, then on the PATH, then in
# the usual install locations.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR i586)
set(DJGPP TRUE)

set(DJGPP_PREFIX "$ENV{DJGPP_PREFIX}" CACHE PATH "DJGPP cross-compiler install prefix")

find_program(DJGPP_GCC
    NAMES i586-pc-msdosdjgpp-gcc
    HINTS "${DJGPP_PREFIX}/bin"
    PATHS C:/djgpp/bin /usr/local/djgpp/bin /opt/djgpp/bin
    REQUIRED
)
get_filename_component(_djgpp_bin "${DJGPP_GCC}" DIRECTORY)

set(CMAKE_C_COMPILER "${DJGPP_GCC}")
set(CMAKE_ASM_COMPILER "${DJGPP_GCC}")
find_program(CMAKE_AR i586-pc-msdosdjgpp-ar HINTS "${_djgpp_bin}" REQUIRED)
find_program(CMAKE_RANLIB i586-pc-msdosdjgpp-ranlib HINTS "${_djgpp_bin}" REQUIRED)
find_program(CMAKE_STRIP i586-pc-msdosdjgpp-strip HINTS "${_djgpp_bin}" REQUIRED)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
