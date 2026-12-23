#!/usr/bin/env python3
"""Single entry point for the deterministic boot probe (see docs/development/PROBE.md)."""
from tools.probe import main

if __name__ == "__main__":
    raise SystemExit(main())
