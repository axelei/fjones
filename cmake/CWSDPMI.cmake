# DJGPP programs need a DPMI host at runtime. CWSDPMI is loaded automatically
# if CWSDPMI.EXE sits next to the program (or on the PATH), so ship it alongside.

set(FJ_CWSDPMI_ZIP "${CMAKE_BINARY_DIR}/_deps/csdpmi7b.zip")
set(FJ_CWSDPMI_DIR "${CMAKE_BINARY_DIR}/_deps/csdpmi7b")

if(NOT EXISTS "${FJ_CWSDPMI_DIR}/bin/CWSDPMI.EXE")
    file(DOWNLOAD
        https://www.delorie.com/pub/djgpp/current/v2misc/csdpmi7b.zip
        "${FJ_CWSDPMI_ZIP}"
        EXPECTED_HASH SHA256=deacda0488e1cdd7c4a9f32fab45662b34c0ed6b2d7d4d13bc07041b62004a8c
        TLS_VERIFY ON
    )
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
