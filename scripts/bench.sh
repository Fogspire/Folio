#!/usr/bin/env bash
#
# Runs the benchmarks in docs/benchmarks.md: sets up the host project, builds it, captures every case and
# writes Tools/bench/results/. Windows only. Takes about an hour with the defaults; nothing else should be
# running on the machine meanwhile.
#
#   ./scripts/bench.sh --host X:/FolioHosts/FolioBench
#   ./scripts/bench.sh --host X:/FolioHosts/FolioBench --runs 1 --steps capture,analyze,report
#
# The host is a project outside this checkout. It is created if missing, with Plugins/Folio, Source, UI/mock,
# UI/recipes and UI/bench linked back here, so the bench always measures the working tree.

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/folio_common.sh"
source "$script_dir/vsenv.sh"

repo_root="$(cd "$script_dir/.." && pwd)"
host="${FOLIO_BENCH_HOST:-}"
engine=""
build=1
passthrough=()

while [[ $# -gt 0 ]]; do
	case "$1" in
		--host)       host="$2"; shift 2 ;;
		--engine-dir) engine="$2"; shift 2 ;;
		--no-build)   build=0; shift ;;
		*)            passthrough+=("$1"); shift ;;
	esac
done

folio_is_windows || folio_die "the bench drives UnrealEditor.exe and runs on Windows only"
[[ -n "$host" ]] || folio_die "pass --host <dir> (or set FOLIO_BENCH_HOST): a project directory outside this checkout"

host="$(cygpath -m "$host")"
repo_win="$(cygpath -m "$repo_root")"
case "$host/" in
	"$repo_win"/*) folio_die "the host must be outside the checkout" ;;
esac

link() {
	local path="$1" target="$2"
	[[ -e "$path" ]] && return
	mkdir -p "$(dirname "$path")"
	powershell -NoProfile -Command "New-Item -ItemType Junction -Path '$(cygpath -w "$path")' -Target '$(cygpath -w "$target")' | Out-Null"
}

mkdir -p "$host"
cp "$repo_root/Tools/bench/Host/FolioBench.uproject" "$host/"
cp -r "$repo_root/Tools/bench/Host/Config" "$host/"
link "$host/Source" "$repo_root/Tools/bench/Host/Source"
link "$host/Plugins/Folio" "$repo_root"
link "$host/UI/mock" "$repo_root/UI/mock"
link "$host/UI/recipes" "$repo_root/rcss/recipes"
link "$host/UI/bench" "$repo_root/Tools/bench/Host/UI"

[[ -n "$engine" ]] || engine="$(folio_resolve_engine "$host")"
engine="$(cygpath -m "$engine")"

if [[ $build -eq 1 ]]; then
	"$engine/Build/BatchFiles/Build.bat" FolioBenchEditor Win64 Development -Project="$host/FolioBench.uproject" -WaitMutex
	[[ -x "$repo_root/bin/win64/uipreview.exe" ]] || "$script_dir/build.sh" --target uipreview
fi

python_bin="$(folio_python)"
exec "$python_bin" "$repo_root/Tools/bench/run.py" --engine "$engine" --host "$host" \
	--out "$repo_win/Tools/bench/results" "${passthrough[@]}"
