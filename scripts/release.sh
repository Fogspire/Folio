#!/usr/bin/env bash
#
# Builds the files for a GitHub release: Folio with prebuilt Win64 binaries for each engine, and
# Folio Studio for Windows. Mac and Linux users build from source.
#
#   ./scripts/release.sh            every engine in $engines below
#   ./scripts/release.sh 5.8 5.9    just those
#
# Needs the launcher (Epic Games Launcher) build of each engine, PluginKit, Node, and the oldest
# MSVC toolset each engine accepts, so a project on any newer toolset can link the static libraries.
# Output goes to build/release/<version>, with the gh command that uploads it.

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/vsenv.sh"
folio_hold_own_window

repo_root="$(cd "$script_dir/.." && pwd)"
# Oldest last: the libraries staged in the working tree are left built for the last one.
engines=(5.9 5.8)
[[ $# -gt 0 ]] && engines=("$@")

# The zips are built from the working tree, so anything uncommitted would ship without being in the tag.
if [[ -n "$(git -C "$repo_root" status --porcelain --untracked-files=no)" ]]; then
	git -C "$repo_root" status --short --untracked-files=no
	folio_die "the working tree has uncommitted changes. Commit or stash them, then package again."
fi

version="$(sed -n 's/.*"VersionName": *"\([^"]*\)".*/\1/p' "$repo_root/Folio.uplugin")"
[[ -n "$version" ]] || folio_die "no VersionName in Folio.uplugin."
out="$repo_root/build/release/$version"
rm -rf "$out"
mkdir -p "$out"

pluginkit="${LOCALAPPDATA:-}/PluginKit/bin/pluginkit"
command -v pluginkit >/dev/null 2>&1 && pluginkit=pluginkit
"$pluginkit" engines >/dev/null 2>&1 || folio_die "PluginKit is not installed, or has never been opened: https://github.com/Vaei/PluginKit"

# The launcher install for a version, as PluginKit lists it.
engine_root() {
	"$pluginkit" engines | awk -v v="$1" '$1 == "*" && $2 == v && $4 == "installed" { $1 = $2 = $3 = $4 = ""; sub(/^ +/, ""); print; exit }'
}

# The oldest MSVC toolset the engine accepts, which UnrealBuildTool's own toolsets can all link against.
minimum_toolset() {
	sed -n 's/.*"MinimumVisualCppVersion": *"\([^"]*\)".*/\1/p' "$1/Engine/Config/Windows/Windows_SDK.json"
}

# Every file a binary user needs, and none of the source-only ones.
check_zip() {
	local listing
	listing="$(unzip -Z1 "$1")"
	local file
	for file in Folio.uplugin Binaries/Win64/UnrealEditor-Folio.dll Binaries/Win64/UnrealEditor-FolioEditor.dll \
		Source/ThirdParty/RmlUiLibrary/lib/Win64/rmlui.lib Source/ThirdParty/RmlUiLibrary/include/RmlUi/Core.h \
		Source/ThirdParty/MsdfgenLibrary/lib/Win64/msdfgen-core.lib Source/ThirdParty/SheenBidiLibrary/lib/Win64/sheenbidi.lib \
		rcss/lib/lib.rml Config/FilterPlugin.ini bin/win64/uipreview.exe bin/win64/msdfbake.exe; do
		grep -qx "Folio/$file\|$file" <<<"$listing" || folio_die "$1 is missing $file."
	done
	! grep -q "^\(Folio/\)\?patches/" <<<"$listing" || folio_die "$1 carries patches/, which would make binary users' builds check them."
}

# uipreview and msdfbake ship in bin/win64 beside the plugin, for testing documents and baking vectors.
echo "== Tools"
"$script_dir/build.sh" --target uipreview
"$script_dir/build.sh" --target msdfbake

for engine in "${engines[@]}"; do
	root="$(engine_root "$engine")"
	[[ -n "$root" && -d "$root" ]] || folio_die "no launcher install of Unreal $engine. Install it from the Epic Games Launcher."
	root="$(cygpath -u "$root")"
	toolset="$(minimum_toolset "$root")"
	[[ -n "$toolset" ]] || folio_die "could not read the minimum MSVC toolset from $root/Engine/Config/Windows/Windows_SDK.json."

	echo "== Unreal $engine: libraries with MSVC $toolset"
	"$script_dir/build_ue_libs.sh" --engine-dir "$root/Engine" --toolset "$toolset"

	echo "== Unreal $engine: plugin"
	# A failed build can leave read-only files (git objects) in PluginKit's output, which it then cannot delete.
	output_root="$(python -c 'import json, os, sys
p = os.path.join(os.environ.get("APPDATA", ""), "PluginKit", "settings.json")
root = json.load(open(p)).get("outputRoot") if os.path.isfile(p) else None
print(root or os.path.join(os.path.expanduser("~"), "Documents", "PluginKit"))')"
	powershell -NoProfile -Command "Remove-Item -Recurse -Force -LiteralPath '$output_root\Folio\$engine' -ErrorAction SilentlyContinue" || true
	report="$out/pluginkit_$engine.json"
	if ! "$pluginkit" build "$repo_root" --engines "$engine" --zip binaries --json >"$report"; then
		folio_die "PluginKit failed for $engine. Its report is $report, and its log is named there."
	fi
	zip="$(python -c 'import json, sys
for step in json.load(open(sys.argv[1]))["steps"]:
    print("\n".join(z.replace(chr(92), "/") for z in step.get("zips", []) if z.endswith("_Binaries.zip")))' "$report" | head -n 1)"
	[[ -f "$zip" ]] || folio_die "PluginKit reported no binaries zip for $engine. See $report."
	check_zip "$zip"
	cp "$zip" "$out/Folio_${version}_UE${engine}_Win64.zip"
done

echo "== Folio Studio"
"$script_dir/studio.sh" package
studio_zip="$out/FolioStudio_${version}_Win64.zip"
# Windows' own tar writes zips; Git Bash's GNU tar reads "X:" as a remote host.
(cd "$repo_root/Tools/studio/release/win-unpacked" && "$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -a -c -f "$(cygpath -w "$studio_zip")" *)
[[ -f "$studio_zip" ]] || folio_die "could not zip Folio Studio."

# Which commit these were built from, so publishing can refuse zips that do not match the tag.
git -C "$repo_root" rev-parse HEAD >"$out/COMMIT"

echo
echo "Done. Release files in $out:"
ls -1 "$out"/*.zip
echo
echo "To publish, push the commit and the v$version tag, then run Publish Release.cmd."
