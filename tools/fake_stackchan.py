#!/usr/bin/env python3
"""Run the simulated StackChan against a pi-companion server.

Thin wrapper around companion.sim.fake_stackchan so it can be started from the
repo root without installing the package:

    python tools/fake_stackchan.py --duration 10 --check
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pi-companion" / "src"))

from companion.sim.fake_stackchan import main

if __name__ == "__main__":
    raise SystemExit(main())
