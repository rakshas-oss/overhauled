#!/usr/bin/env bash
# Validate workflow structure, expressions, and embedded shell scripts without executing jobs.
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
for tool in actionlint shellcheck; do
  if ! command -v "$tool" >/dev/null; then
    printf 'Workflow syntax validation requires %s on PATH.\n' "$tool" >&2
    exit 1
  fi
done

exec actionlint -oneline -shellcheck "$(command -v shellcheck)"
