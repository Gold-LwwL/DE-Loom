#!/usr/bin/env bash
# Guard + executor for X11 integration ctest entries (P0-F).
# Skips (exit 0) when no DISPLAY is available or the X11 tool is missing;
# otherwise runs the tool with the caller's remaining arguments.
set -u
tool="${1:-}"
if [ -z "${DISPLAY:-}" ] || [ ! -x "${tool}" ]; then
  echo "skip: no DISPLAY or x11 tooling"
  exit 0
fi
exec "${tool}" "${@:2}"
