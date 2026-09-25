#!/usr/bin/env python3
"""Run the simulated ESP32-P4 body display against a pi-companion server.

Thin wrapper around companion.sim.fake_body so it can be started from the
repo root without installing the package:

    python tools/fake_body.py --duration 10 --check
    python tools/fake_body.py --touch-every 3 --button-every 5
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pi-companion" / "src"))

from companion.sim.fake_body import main

if __name__ == "__main__":
    raise SystemExit(main())
