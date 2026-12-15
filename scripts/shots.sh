#!/usr/bin/env bash
# Renders a set of screens in parallel and diffs them against a baseline. Run --help for the arguments.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=folio_common.sh
. "$here/scripts/folio_common.sh"

exec "$(folio_python)" "$here/Tools/shots/shots.py" "$@"
