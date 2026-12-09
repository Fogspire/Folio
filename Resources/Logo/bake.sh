#!/usr/bin/env bash
# Bakes the logo document into Resources/Icon*.png and the press kit's logo files. Needs uipreview built.
#
#   ./Resources/Logo/bake.sh
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
uip="$repo/bin/win64/uipreview.exe"
[[ -x "$uip" ]] || uip="$repo/bin/linux/uipreview"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

cd "$here"
python build_logo.py
"$uip" UI/logo.rml --root . --size 4200x2000 --dp-ratio 2 --strict \
	--bake "#wordmark=$out/wordmark.png" --bake "#band=$out/marquee.png" --bake "#icon=$out/icon.png"

# The icon is baked once at 1024 and scaled down, which is sharper at 20 and 32 than laying it out that small.
python - "$out" "$repo" <<'PY'
import sys, shutil
from PIL import Image
out, repo = sys.argv[1], sys.argv[2]
icon = Image.open(out + '/icon.png')
for size in (20, 128, 256, 512):
    icon.resize((size, size), Image.LANCZOS).save('%s/Resources/Icon%d.png' % (repo, size))
icon.save(repo + '/docs/press/folio_icon_1024.png')
icon.resize((256, 256), Image.LANCZOS).save(repo + '/docs/press/folio_icon_256.png')
shutil.copy(out + '/wordmark.png', repo + '/docs/press/folio_wordmark.png')
shutil.copy(out + '/marquee.png', repo + '/docs/press/folio_marquee.png')
PY
echo "Baked the icons into Resources/ and the logo into docs/press/."
