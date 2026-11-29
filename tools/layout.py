"""Version-aware guest addresses of ExeFS modules."""

import os
import sys
from pathlib import Path

try:
    from .nso import NsoError, header
except ImportError:
    from nso import NsoError, header


MODULES_LO = 0x7000000000
MODULES_HI = 0x7080000000
PAGE = 0x1000
LOAD_ORDER = ["main"] + [f"subsdk{i}" for i in range(10)] + ["sdk"]
GAME_SUBSDKS = {"93a98177f8bc854f": [f"subsdk{i}" for i in range(5)]}
GAME_VERSIONS = {"93a98177f8bc854f": "1.0.0"}


class LayoutError(Exception):
    """The selected modules cannot be mapped as the target game version."""


def image_size(info):
    """Compute page-rounded image size from segment addresses and BSS length."""
    end = max(
        info["text"][0] + info["text"][1],
        info["rodata"][0] + info["rodata"][1],
        info["data"][0] + info["data"][1] + info["bss"],
    )
    return (end + PAGE - 1) & ~(PAGE - 1)


def compute(exefs):
    """Return `(name, base, size, build_id)` tuples in Switch load order."""
    exefs = Path(exefs)
    layout = []
    base = MODULES_LO
    for name in LOAD_ORDER:
        path = exefs / name
        if not path.is_file():
            continue
        try:
            info = header(path)
        except NsoError as exc:
            raise LayoutError(str(exc)) from exc
        size = image_size(info)
        layout.append((name, base, size, info["build_id"]))
        base += size
    return layout


def problems(layout):
    """Describe why this layout is invalid for the supported base game."""
    names = [module[0] for module in layout]
    why = []
    for required in ("main", "sdk"):
        if required not in names:
            why.append(f"no {required} module")
    if len(names) != len(set(names)):
        why.append("duplicate module name")
    main = next((module for module in layout if module[0] == "main"), None)
    known_subsdks = None
    if main:
        known_subsdks = GAME_SUBSDKS.get(main[3][:16])
        if known_subsdks is None:
            why.append(f"unknown main build id {main[3][:16] or '<empty>'}")
        else:
            for name in known_subsdks:
                if name not in names:
                    why.append(f"no {name} module for main build {main[3][:16]}")
            for name in names:
                if name.startswith("subsdk") and name not in known_subsdks:
                    why.append(f"{name} is not part of main build {main[3][:16]}")
    end = layout[-1][1] + layout[-1][2] if layout else MODULES_LO
    if end > MODULES_HI:
        why.append(f"the modules end at {end:#x}, past {MODULES_HI:#x}")
    return why


def checked(exefs):
    """Compute the module layout or raise `LayoutError` with actionable details."""
    layout = compute(exefs)
    why = problems(layout)
    if why:
        raise LayoutError(f"{exefs}: " + "; ".join(why))
    return layout


def text(layout):
    return (
        "# module layout (tools/layout.py), load order: name, guest base, image size, NSO build id\n"
        + "".join(f"{name} {base:#x} {size:#x} {build_id}\n" for name, base, size, build_id in layout)
    )


def read(path):
    """Read a layout.txt written by this module."""
    out = []
    for line in Path(path).read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            name, base, size, build_id = line.split()
            out.append((name, int(base, 16), int(size, 16), build_id))
    return out


def c_source(layout):
    """Generate the module table compiled into `pcgame`; no game-derived strings beyond module metadata."""
    lines = ["// Generated from the player's NSO headers.\n#include \"gamelib.h\"\n\n"]
    for name, *_ in layout:
        lines.append(
            f"extern const uint64_t {name}_fn_addrs[];\n"
            f"extern const GuestFn {name}_fn_ptrs[];\n"
            f"extern const uint64_t {name}_fn_count;\n"
        )
    lines.append("\nconst PcGameModule pcgame_modules[] = {\n")
    for name, base, size, build_id in layout:
        lines.append(
            f'    {{"{name}", {base:#x}ull, {size:#x}ull, "{build_id}", '
            f"{name}_fn_addrs, {name}_fn_ptrs, &{name}_fn_count}},\n"
        )
    version = GAME_VERSIONS.get(next((m[3][:16] for m in layout if m[0] == "main"), ""), "unknown")
    lines.append(
        "};\n"
        "const size_t pcgame_module_count = sizeof pcgame_modules / sizeof pcgame_modules[0];\n"
        f'const char pcgame_version[] = "{version}";\n'
    )
    return "".join(lines)


def write_if_changed(path, content):
    path = Path(path)
    try:
        if path.read_text() == content:
            return
    except FileNotFoundError:
        pass
    path.write_text(content)


def write(layout, outdir):
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    write_if_changed(outdir / "layout.txt", text(layout))
    write_if_changed(outdir / "layout.c", c_source(layout))


def show(layout):
    for name, base, size, build_id in layout:
        print(f"  {name:8s} {base:#x}-{base + size:#x}  {size / 2**20:7.1f} MiB  build {build_id}")


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) not in (1, 2):
        print("usage: layout.py <exefs_dir> [outdir]", file=sys.stderr)
        return 2
    try:
        layout = checked(argv[0])
    except LayoutError as exc:
        print(f"layout: {exc}", file=sys.stderr)
        return 1
    show(layout)
    if len(argv) == 2:
        write(layout, argv[1])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
