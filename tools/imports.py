"""Classify dynamic imports by guest export, host HLE, weak, or unresolved."""

import argparse
import json
import sys
from pathlib import Path

try:
    from .nso import Nso, NsoError
    from .layout import checked
except ImportError:
    from nso import Nso, NsoError
    from layout import checked


class ImportReport:
    def __init__(self, by_module, duplicate_exports):
        self.by_module = by_module
        self.duplicate_exports = sorted(set(duplicate_exports))
        self.total = {kind: 0 for kind in ("guest", "hle", "weak", "unresolved")}
        for module in by_module.values():
            for kind in self.total:
                self.total[kind] += len(module[kind])

    def json(self):
        return json.dumps(
            {"by_module": self.by_module, "duplicate_exports": self.duplicate_exports, "total": self.total},
            sort_keys=True,
            indent=2,
        )


def scan(modules, hle_names):
    """Classify real or synthetic module objects without mutating them."""
    exports = {}
    owners = {}
    duplicate_exports = []
    for module_name, module in sorted(modules.items()):
        for symbol in module.exports():
            name = symbol[0]
            if not name:
                continue
            if name in exports:
                duplicate_exports.append(name)
            exports[name] = module_name
            owners.setdefault(name, set()).add(module_name)

    by_module = {}
    for module_name, module in sorted(modules.items()):
        kinds = {kind: [] for kind in ("guest", "hle", "weak", "unresolved")}
        for symbol in module.imports():
            name, info, shndx, value, size = symbol
            if not name:
                continue
            if name in exports:
                kinds["guest"].append(name)
            elif name in hle_names:
                kinds["hle"].append(name)
            elif shndx == 0 and ((info >> 4) == 0x2):
                kinds["weak"].append(name)
            else:
                kinds["unresolved"].append(name)
        for kind in kinds:
            kinds[kind] = sorted(set(kinds[kind]))
        by_module[module_name] = kinds
    return ImportReport(by_module, duplicate_exports)


def read_hle_names(path):
    path = Path(path)
    if not path.is_file():
        return set()
    names = set()
    for line in path.read_text(errors="replace").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            names.add(line)
    return names


def main(argv=None):
    parser = argparse.ArgumentParser(description="Report Snipperclips NSO import coverage")
    parser.add_argument("exefs")
    parser.add_argument("--hle", default=None)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    exefs = Path(args.exefs)
    if not exefs.is_dir():
        print(f"imports: exefs directory not found: {exefs}", file=sys.stderr)
        return 1
    try:
        layout = checked(exefs)
    except Exception as exc:
        print(f"imports: {exc}", file=sys.stderr)
        return 1

    modules = {}
    for name, _base, _size, _build_id in layout:
        try:
            modules[name] = Nso(exefs / name)
        except (NsoError, OSError) as exc:
            print(f"imports: {exc}", file=sys.stderr)
            return 1
    hle_names = read_hle_names(args.hle) if args.hle else set()
    report = scan(modules, hle_names)
    print(report.json() if args.json else format_text(report))
    return 0


def format_text(report):
    lines = ["dynamic import coverage:"]
    for name in sorted(report.by_module):
        kinds = report.by_module[name]
        lines.append(
            f"  {name}: guest={len(kinds['guest'])} hle={len(kinds['hle'])} "
            f"weak={len(kinds['weak'])} unresolved={len(kinds['unresolved'])}"
        )
    lines.append(
        "total: " + " ".join(f"{kind}={count}" for kind, count in sorted(report.total.items()))
    )
    if report.duplicate_exports:
        lines.append("duplicate exports: " + ", ".join(report.duplicate_exports))
    return "\n".join(lines)


if __name__ == "__main__":
    raise SystemExit(main())
