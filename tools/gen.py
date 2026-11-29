"""Paper Cut code-generation entry points and output safety."""

import argparse
import sys
from pathlib import Path

try:
    from .layout import checked, write
except ImportError:
    from layout import checked, write


def safe_output_dir(exefs, output):
    exefs = Path(exefs).resolve()
    output = Path(output).resolve()
    for protected in (exefs, exefs.parent, exefs.parent / "romfs"):
        try:
            output.relative_to(protected)
        except ValueError:
            continue
        raise ValueError(f"refusing unsafe output path: {output}")
    if output == exefs:
        raise ValueError(f"refusing unsafe output path: {output}")
    return output


def write_layout_outputs(layout, output):
    output = Path(output).resolve()
    write(layout, output)


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("exefs")
    parser.add_argument("output", nargs="?", default="generated")
    args = parser.parse_args(argv)
    exefs = Path(args.exefs)
    output = safe_output_dir(exefs, args.output)
    try:
        layout = checked(exefs)
    except Exception as exc:
        print(f"gen: {exc}", file=sys.stderr)
        return 1
    write_layout_outputs(layout, output)
    print(f"gen: layout written to {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
