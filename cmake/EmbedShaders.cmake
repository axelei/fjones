# Writes a C file with the bytes of compiled shaders (cmake -DOUT=file.c -DFILES="a.dksh;b.dksh" -P EmbedShaders.cmake):
# for a.dksh, `const unsigned char hw_shader_a[]` and `const unsigned hw_shader_a_size`.
set(text "/* Made by cmake/EmbedShaders.cmake from the shaders in src/platform/switch_shaders: do not edit. */\n")
foreach(f IN LISTS FILES)
    get_filename_component(name "${f}" NAME_WE)
    file(READ "${f}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(LENGTH "${hex}" hexlen)
    math(EXPR size "${hexlen} / 2")
    string(APPEND text "const unsigned char hw_shader_${name}[] __attribute__((aligned(256))) = {${bytes}0};\n")
    string(APPEND text "const unsigned hw_shader_${name}_size = ${size};\n")
endforeach()
file(WRITE "${OUT}" "${text}")
