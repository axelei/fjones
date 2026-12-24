# DJGPP programs need a DPMI host at runtime. CWSDPMI is loaded automatically
# if CWSDPMI.EXE sits next to the program (or on the PATH), so ship it alongside.

set(FJ_CWSDPMI_ZIP "${CMAKE_BINARY_DIR}/_deps/csdpmi7b.zip")
set(FJ_CWSDPMI_DIR "${CMAKE_BINARY_DIR}/_deps/csdpmi7b")
# FJ_DOWNLOADS (environment): a folder the zip is kept in between builds (the CI caches it).
if(NOT "$ENV{FJ_DOWNLOADS}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{FJ_DOWNLOADS}/csdpmi7b.zip" FJ_CWSDPMI_ZIP)
endif()

if(NOT EXISTS "${FJ_CWSDPMI_DIR}/bin/CWSDPMI.EXE")
    # DJGPP's own site, then mirrors of it: it has been unreachable before. Whichever
    # answers, the file has to be this one.
    set(sha deacda0488e1cdd7c4a9f32fab45662b34c0ed6b2d7d4d13bc07041b62004a8c)
    set(got "")
    if(EXISTS "${FJ_CWSDPMI_ZIP}")
        file(SHA256 "${FJ_CWSDPMI_ZIP}" got)
    endif()
    foreach(base
            https://www.delorie.com/pub/djgpp
            https://www.mirrorservice.org/sites/ftp.delorie.com/pub/djgpp
            https://ftp.fu-berlin.de/pc/languages/djgpp
            https://na.mirror.garr.it/mirrors/djgpp)
        if(NOT got STREQUAL sha)
            file(DOWNLOAD ${base}/current/v2misc/csdpmi7b.zip "${FJ_CWSDPMI_ZIP}"
                TLS_VERIFY ON TIMEOUT 60 STATUS status)
            list(GET status 0 code)
            if(code EQUAL 0)
                file(SHA256 "${FJ_CWSDPMI_ZIP}" got)
            endif()
        endif()
    endforeach()
    if(NOT got STREQUAL sha)
        message(FATAL_ERROR "CWSDPMI (csdpmi7b.zip) could not be downloaded from DJGPP's site or its mirrors")
    endif()
    file(ARCHIVE_EXTRACT
        INPUT "${FJ_CWSDPMI_ZIP}"
        DESTINATION "${FJ_CWSDPMI_DIR}"
        PATTERNS bin/CWSDPMI.EXE bin/cwsdpmi.doc
    )
endif()

function(fj_copy_cwsdpmi target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FJ_CWSDPMI_DIR}/bin/CWSDPMI.EXE"
            "$<TARGET_FILE_DIR:${target}>/CWSDPMI.EXE"
        VERBATIM
    )
endfunction()
