#!/usr/bin/env bash
#
# Publishes the files Package Release.cmd built as the GitHub release for this version: creates the
# release on the v<version> tag with that version's CHANGELOG section as its notes, or replaces the
# files on a release that already exists.
#
#   ./scripts/publish.sh
#
# Needs the GitHub CLI (gh), signed in. The commit and its tag have to be pushed first; this script
# never pushes.

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/vsenv.sh"
folio_hold_own_window

repo_root="$(cd "$script_dir/.." && pwd)"
cd "$repo_root"

version="$(sed -n 's/.*"VersionName": *"\([^"]*\)".*/\1/p' Folio.uplugin)"
[[ -n "$version" ]] || folio_die "no VersionName in Folio.uplugin."
tag="v$version"
out="build/release/$version"

command -v gh >/dev/null 2>&1 || folio_die "the GitHub CLI is not installed: https://cli.github.com"
gh auth status >/dev/null 2>&1 || folio_die "the GitHub CLI is not signed in. Run: gh auth login"

shopt -s nullglob
files=("$out"/*.zip)
[[ ${#files[@]} -gt 0 ]] || folio_die "no release files in $out. Run Package Release.cmd first."

git rev-parse -q --verify "refs/tags/$tag" >/dev/null || folio_die "there is no $tag tag. Tag the commit you packaged first."
local_commit="$(git rev-parse "$tag^{}")"
remote_commit="$(git ls-remote origin "refs/tags/$tag^{}" | cut -f1)"
[[ -n "$remote_commit" ]] || remote_commit="$(git ls-remote origin "refs/tags/$tag" | cut -f1)"
[[ -n "$remote_commit" ]] || folio_die "$tag is not on GitHub yet. Push the commit and the tag first: git push origin HEAD $tag"
[[ "$remote_commit" == "$local_commit" ]] || folio_die "$tag on GitHub is $remote_commit, but here it is $local_commit. Push the tag again: git push -f origin $tag"
built="$(cat "$out/COMMIT" 2>/dev/null || true)"
[[ "$built" == "$local_commit" ]] || folio_die "the files in $out were built from ${built:-an unknown commit}, not $tag ($local_commit). Run Package Release.cmd again."

# The version's section of the changelog, without its heading.
notes="$out/notes.md"
awk -v v="## $version" '$0 == v { on = 1; next } on && /^## / { exit } on' CHANGELOG.md >"$notes"
[[ -s "$notes" ]] || folio_die "CHANGELOG.md has no '## $version' section to use as the release notes."

if gh release view "$tag" >/dev/null 2>&1; then
	echo "Replacing the files on the existing $tag release..."
	gh release upload "$tag" "${files[@]}" --clobber
else
	echo "Creating the $tag release..."
	gh release create "$tag" "${files[@]}" --verify-tag --title "Folio $version" --notes-file "$notes"
fi

echo
echo "Published: $(gh release view "$tag" --json url --jq .url)"
