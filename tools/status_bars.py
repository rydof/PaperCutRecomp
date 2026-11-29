"""Render evidence-driven progress bars from docs/STATUS.md."""

import argparse
import re
from pathlib import Path


_HEADING = re.compile(r"^### (.+) \((\d+)%\)\s*$")
_PROGRESS_ROW = re.compile(
    r"!\[(\d+)%\]\(media/progress/(\d+)\.svg\).*?\|\s*x(\d+)\s*\|"
)


def _is_separator_row(line):
    cells = line.strip().strip("|").split("|")
    return len(cells) > 1 and all(
        not cell.strip().strip(":").strip("-").strip() for cell in cells
    )


def weighted_mean(parts):
    parts = list(parts)
    if not parts:
        return 0
    for progress, weight in parts:
        if not 0 <= progress <= 100:
            raise ValueError(f"percentage must be between 0 and 100: {progress}")
        if weight <= 0:
            raise ValueError(f"weight must be positive: {weight}")
    total_weight = sum(weight for _progress, weight in parts)
    return sum(progress * weight for progress, weight in parts) // total_weight


def parse_status_progress(text):
    """Return area percentages, overall percentage, and referenced detail percentages."""
    sections = []
    current = None
    seen_names = set()
    table_state = "outside"

    for line_number, line in enumerate(text.splitlines(), start=1):
        heading = _HEADING.match(line)
        if line.startswith("### ") and heading is None:
            raise ValueError(f"line {line_number}: malformed progress area heading")
        if heading:
            if current is not None:
                sections.append(current)
            name, share_text = heading.groups()
            if name in seen_names:
                raise ValueError(f"line {line_number}: duplicate progress area {name!r}")
            seen_names.add(name)
            share = int(share_text)
            if share <= 0 or share > 100:
                raise ValueError(f"line {line_number}: area share must be between 1 and 100")
            current = {
                "name": name,
                "share": share,
                "line": line_number,
                "parts": [],
            }
            table_state = "outside"
        elif line.startswith("## ") and not line.startswith("### "):
            if current is not None:
                sections.append(current)
                current = None
            table_state = "outside"
        elif current is not None and line.lstrip().startswith("|"):
            if _is_separator_row(line):
                if table_state != "header":
                    raise ValueError(f"line {line_number}: unexpected table separator")
                table_state = "rows"
                continue
            if table_state == "outside":
                columns = {cell.strip().lower() for cell in line.strip().strip("|").split("|")}
                if {"progress", "weight"}.issubset(columns):
                    table_state = "header"
                    continue
                raise ValueError(f"line {line_number}: malformed progress table header")
            if table_state != "rows":
                raise ValueError(f"line {line_number}: expected progress table separator")
            row = _PROGRESS_ROW.search(line)
            if not row:
                raise ValueError(f"line {line_number}: malformed progress row")
            percentage_text, path_percentage_text, weight_text = row.groups()
            percentage = int(percentage_text)
            path_percentage = int(path_percentage_text)
            weight = int(weight_text)
            if percentage != path_percentage:
                raise ValueError(
                    f"line {line_number}: progress image path does not match percentage"
                )
            if not 0 <= percentage <= 100:
                raise ValueError(
                    f"line {line_number}: percentage must be between 0 and 100"
                )
            if weight <= 0:
                raise ValueError(f"line {line_number}: weight must be positive")
            current["parts"].append((percentage, weight))
        elif current is not None:
            if not line.strip():
                table_state = "outside"
            elif table_state == "rows":
                raise ValueError(f"line {line_number}: malformed progress row")

    if current is not None:
        sections.append(current)
    if not sections:
        raise ValueError("line 1: no progress areas found")

    for section in sections:
        if not section["parts"]:
            raise ValueError(
                f"line {section['line']}: area {section['name']!r} has no progress rows"
            )
    share_total = sum(section["share"] for section in sections)
    if share_total != 100:
        last_line = sections[-1]["line"]
        raise ValueError(
            f"line {last_line}: area shares must sum to 100 (got {share_total})"
        )

    area_progress = {
        section["name"]: weighted_mean(section["parts"]) for section in sections
    }
    overall = weighted_mean(
        (area_progress[section["name"]], section["share"])
        for section in sections
    )
    detail_values = {
        percentage
        for section in sections
        for percentage, _weight in section["parts"]
    }
    return area_progress, overall, detail_values


def _svg_content(progress):
    if not 0 <= progress <= 100:
        raise ValueError(f"percentage must be between 0 and 100: {progress}")
    width = 172 * progress / 100
    fill = (
        f'<rect x="4" y="4" width="{width:g}" height="18" rx="3" fill="#c45b42"/>'
        if width
        else ""
    )
    return (
        '<svg xmlns="http://www.w3.org/2000/svg" width="180" height="26" '
        'viewBox="0 0 180 26" role="img" '
        f'aria-label="{progress}%"><rect x="1" y="1" width="178" height="24" '
        'rx="4" fill="#f3ead8" stroke="#29251f" stroke-width="1"/>'
        f'{fill}<path d="M47 4v18 M90 4v18 M133 4v18" stroke="#29251f" '
        'stroke-opacity=".16"/><text x="90" y="17" text-anchor="middle" '
        'font-family="ui-monospace,Menlo,monospace" font-size="11" font-weight="600" '
        'fill="#29251f">'
        f'{progress}%</text></svg>\n'
    )


def write_progress_svg(path, progress):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    content = _svg_content(progress)
    if not path.exists() or path.read_text(encoding="utf-8") != content:
        path.write_text(content, encoding="utf-8")


def sync_progress(status_path, output_dir, check=False):
    status_path = Path(status_path)
    output_dir = Path(output_dir)
    _areas, overall, detail_values = parse_status_progress(
        status_path.read_text(encoding="utf-8")
    )
    expected = {
        output_dir / f"{percentage}.svg": _svg_content(percentage)
        for percentage in sorted(detail_values)
    }
    expected[output_dir / "overall.svg"] = _svg_content(overall)

    if check:
        return [
            path
            for path, content in expected.items()
            if not path.is_file() or path.read_text(encoding="utf-8") != content
        ]

    for path, content in expected.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_text(encoding="utf-8") != content:
            path.write_text(content, encoding="utf-8")
    return []


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--status", type=Path, default=Path("docs/STATUS.md"))
    parser.add_argument(
        "--output-dir", type=Path, default=Path("docs/media/progress")
    )
    args = parser.parse_args(argv)

    if args.check:
        mismatches = sync_progress(args.status, args.output_dir, check=True)
        if mismatches:
            paths = ", ".join(str(path) for path in mismatches)
            print(f"status: missing or stale progress SVGs: {paths}")
            return 1
    else:
        sync_progress(args.status, args.output_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
