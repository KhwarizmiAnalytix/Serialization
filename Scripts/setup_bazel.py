#!/usr/bin/env python3
"""Bazel counterpart of setup.py.

Usage:
    python Scripts/setup_bazel.py config.build.test
"""

import sys

from helpers import cli as cli_helper

if __name__ == "__main__":
    sys.exit(cli_helper.dispatch_bazel(sys.argv[1:], force=True))
