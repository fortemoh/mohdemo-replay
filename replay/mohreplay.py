#!/usr/bin/env python3
"""Starts the app from anywhere, as `python3 -m replay` does from the repository."""

import os
import sys

sys.path[0] = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))

from replay.__main__ import main  # noqa: E402

sys.exit(main())
