#!/usr/bin/env bash
# Push master to GitLab and the forge; with a version, also publish the release on both.
#
#   tools/publish.sh                      # push master to gitlab + forge
#   tools/publish.sh 0.2.13 notes.md      # also tag v0.2.13 and release it on both, with
#                                         # ttt2_setup.exe + ttt2_setup.zip from port/build-o1, and
#                                         # TTT2-Recomp-0.2.13-Windows-x64.zip for RecompLauncher
#                                         # (ttt2_setup_probe.exe, the asInvoker twin, as
#                                         # ttt2_setup.exe + recomplauncher.json: the launcher's
#                                         # setup step must not ask for admin rights)
#
# Needs: glab logged in (GitLab), tea logged in as "forge" (git.8gramlabs.com).
# Never force-pushes: a rejected push stops the script.
set -euo pipefail
cd "$(dirname "$0")/.."

GLAB="${GLAB:-$LOCALAPPDATA/Programs/glab/glab}"
TEA="${TEA:-$LOCALAPPDATA/Microsoft/WinGet/Packages/Gitea.tea_Microsoft.Winget.Source_8wekyb3d8bbwe/tea.exe}"
GL_REPO="octagram-labs-group/TTT2-Recomp"
FJ_REPO="8gramlabs/TTT2-Recomp"

git push gitlab master
git push forge master

VERSION="${1:-}"
[ -z "$VERSION" ] && { echo "pushed master to gitlab and forge"; exit 0; }
NOTES="${2:?notes file (markdown) required with a version}"
TAG="v$VERSION"
EXE="port/build-o1/setup/ttt2_setup.exe"
PROBE="port/build-o1/setup/ttt2_setup_probe.exe"
RLZIP="TTT2-Recomp-$VERSION-Windows-x64.zip"

grep -q "set(TTT2_VERSION \"$VERSION\")" port/CMakeLists.txt || { echo "TTT2_VERSION in port/CMakeLists.txt is not $VERSION"; exit 1; }
[ "$(head -c2 "$EXE")" = "MZ" ] || { echo "$EXE missing or not an exe"; exit 1; }
[ "$(head -c2 "$PROBE")" = "MZ" ] || { echo "$PROBE missing or not an exe"; exit 1; }

STAGE="$(mktemp -d)"
cp "$EXE" "$STAGE/ttt2_setup.exe"
python -c "import zipfile,sys; z=zipfile.ZipFile(sys.argv[1],'w',zipfile.ZIP_DEFLATED,compresslevel=9); z.write(sys.argv[2],'ttt2_setup.exe'); z.close()" \
    "$STAGE/ttt2_setup.zip" "$STAGE/ttt2_setup.exe"
python -c "import zipfile,sys; z=zipfile.ZipFile(sys.argv[1],'w',zipfile.ZIP_DEFLATED,compresslevel=9); z.write(sys.argv[2],'ttt2_setup.exe'); z.write(sys.argv[3],'recomplauncher.json'); z.close()" \
    "$STAGE/$RLZIP" "$PROBE" recomplauncher.json

git tag -a "$TAG" -m "TTT2 Recomp $VERSION" 2>/dev/null || echo "tag $TAG exists, reusing it"
git push gitlab "refs/tags/$TAG"
git push forge "refs/tags/$TAG"

( cd "$STAGE" && "$GLAB" release create "$TAG" ttt2_setup.zip ttt2_setup.exe "$RLZIP" \
    --name "TTT2 Recomp $VERSION" --notes-file "$OLDPWD/$NOTES" -R "$GL_REPO" )

# Same body as release-sync.py writes, so its daily run sees the release as done.
BODY="$(cat "$NOTES")

_Mirrored from GitLab release $TAG._"
"$TEA" release create --login forge --repo "$FJ_REPO" --tag "$TAG" --title "TTT2 Recomp $VERSION" \
    --note "$BODY" --asset "$STAGE/ttt2_setup.exe" --asset "$STAGE/ttt2_setup.zip" --asset "$STAGE/$RLZIP"

rm -rf "$STAGE"
echo "released $TAG on gitlab and forge"
