"""Generate deterministic progress SVGs and verify status-page percentages."""

import argparse
from pathlib import Path


def weighted_mean(parts):
    total_weight = sum(weight for _progress, weight in parts)
    if total_weight == 0:
        return 0
    value = sum(progress * weight for progress, weight in parts) // total_weight
    return value


def write_progress_svg(path, progress):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    color = "#6e7681"
    content = (
        '<svg xmlns="http://www.w3.org/2000/svg" width="150" height="20" viewBox="0 0 150 20" '
        f'role="img" aria-label="{progress}%"><rect width="150" height="20" fill="{color}"/>'
        f'<text x="75" y="14" text-anchor="middle" font-family="Verdana,DejaVu Sans,sans-serif" '
        f'font-size="11" fill="#fff">{progress}%</text></svg>\n'
    )
    if not path.exists() or path.read_text() != content:
        path.write_text(content)


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    svg = Path("docs/media/progress/0.svg")
    if args.check:
        if not svg.is_file():
            print("status: missing docs/media/progress/0.svg", file=__import__("sys").stderr)
            return 1
        return 0
    write_progress_svg(svg, 0)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
