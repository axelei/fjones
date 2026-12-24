#!/usr/bin/env python3
"""Compiles the PS4's shaders (src/platform/ps4_shaders/*.vert and *.frag) into ps4_shaders.h there.

The PS4 has no GLSL compiler, and the build doesn't need one: the header is committed, and this is run only
when a shader changes. It takes a checkout of PS4GL_GNM (the driver of src/third_party/ps4gl, whose
tools/shadersbC.py does the work) and LLVM with its AMDGPU target on the PATH (clang, llvm-link, opt, llc,
llvm-objcopy):

    python3 tools/ps4_shaders.py PATH/TO/PS4GL_GNM
"""

import os
import subprocess
import sys
import tempfile

SHADERS = ["scene.vert", "scene.frag", "picture.vert", "picture.frag"]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    compiler = os.path.join(sys.argv[1], "tools", "shadersbC.py")
    if not os.path.isfile(compiler):
        sys.exit("no tools/shadersbC.py under " + sys.argv[1])
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "platform", "ps4_shaders")
    out = ["/* Compiled from the GLSL files here by tools/ps4_shaders.py: do not edit. */", "#include <stdint.h>", ""]
    with tempfile.TemporaryDirectory() as tmp:
        for name in SHADERS:
            binary = os.path.join(tmp, name + ".sb")
            subprocess.run([sys.executable, compiler, os.path.join(here, name), "-o", binary], check=True,
                           env=dict(os.environ, PYTHONIOENCODING="utf-8"))
            with open(binary, "rb") as f:
                data = f.read()
            out.append("static const uint8_t ps4_%s_sb[%d] = {" % (name.replace(".", "_"), len(data)))
            out += ["    " + " ".join("0x%02x," % c for c in data[i:i + 20]) for i in range(0, len(data), 20)]
            out.append("};")
    with open(os.path.join(here, "ps4_shaders.h"), "w", newline="\n") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
