"""Stage embedded notices from the verified, pinned raylib source tree.

The ranges below are inclusive, one-based lines of license text. Keep them
in sync with the macOS archive's external includes when changing the pin.
"""
from pathlib import Path
import sys


src = Path(sys.argv[1])
external = src / "external"


def excerpt(path, first, last, marker):
    lines = path.read_text(encoding="utf-8").splitlines()
    text = "\n".join(lines[first-1:last])
    if last > len(lines) or marker not in text:
        sys.exit(f"Review third-party license range: {path}:{first}-{last}")
    return text


def emit(name, text):
    print(f"\n=== {name} ===\n\n{text}")


print("Embedded notices for the macOS raylib archive. See also raylib.LICENSE and glfw.LICENSE.")
for path, first in (("rlgl.h", 89), ("raymath.h", 38), ("external/rprand.h", 41),
                    ("external/rltexgpu.h", 66)):
    emit(path, excerpt(src / path, first, first + 17, "source distribution."))

for path, first, last, marker in (
    ("rprand.h", 254, 262, "David Blackman"),
    ("rprand.h", 294, 302, "Sebastiano Vigna"),
    ("glfw/src/mappings.h", 37, 59, "Sam Lantinga"),
    ("glad.h", 2043, 2062, "Khronos Group"),
    ("sdefl.h", 73, 109, "Micha Mettke"),
    ("sinfl.h", 74, 110, "Micha Mettke"),
    ("cgltf.h", 6877, 6899, "Serge A. Zaitsev"),
    ("cgltf.h", 7219, 7240, "Johannes Kuhlmann"),
    ("m3d.h", 2, 25, "bzt"),
    ("par_shapes.h", 2135, 2155, "Philip Rideout"),
    ("tinyobj_loader_c.h", 2, 22, "Syoyo Fujita"),
    ("vox_loader.h", 2, 22, "Johann Nadalutti"),
    ("jar_mod.h", 1, 1, "Joshua Reisenauer"),
    ("jar_xm.h", 1, 12, "Romain"),
    ("miniaudio.h", 95821, 95863, "MIT No Attribution"),
    ("dr_mp3.h", 5362, 5412, "MIT No Attribution"),
    ("dr_wav.h", 9062, 9104, "MIT No Attribution"),
):
    emit("external/" + path, excerpt(external / path, first, last, marker))

# QOI and QOA carry SPDX identifiers. Include the full MIT grant with them.
emit("external/qoi.h, external/qoa.h, external/qoaplay.c", "\n\n".join([
    excerpt(external / "qoi.h", 3, 4, "SPDX-License-Identifier: MIT"),
    excerpt(external / "qoa.h", 3, 4, "SPDX-License-Identifier: MIT"),
    excerpt(external / "qoaplay.c", 9, 29, "Permission is hereby granted"),
]))

stb = ("stb_image.h", "stb_image_resize2.h", "stb_image_write.h", "stb_perlin.h",
       "stb_rect_pack.h", "stb_truetype.h", "stb_vorbis.c")
terms, = {"\n".join((external / name).read_text().splitlines()[-39:-1]) for name in stb}
if "Sean Barrett" not in terms or "ALTERNATIVE B" not in terms:
    sys.exit("Review stb license blocks")
emit(", ".join("external/" + name for name in stb), terms)
