#!/usr/bin/env bash
# Packs a built target into an LHA archive with an Aminet-style drawer: scripts/package.sh <target>
# writes build/dist/expclient-<version>-<target>.lha (needs lha, e.g. jlha-utils, on the host).
set -euo pipefail
cd "$(dirname "$0")/.."
target=${1:?usage: scripts/package.sh <target>}
version=$(cat VERSION)
stage="build/stage-$target/expclient"
mkdir -p "$stage/lib" "$stage/include/exponential" "$stage/examples" build/dist
cp "build/$target/expcat" "$stage/"
[ -f "build/$target/ExpReader" ] && cp "build/$target/ExpReader" "$stage/"
cp "build/$target/libexpclient.a" "$stage/lib/"
cp include/exponential/*.h "$stage/include/exponential/"
cp -r examples/cli examples/reader "$stage/examples/"
cp expclient.readme README.md CHANGELOG.md LICENSING.md LICENSE-MIT LICENSE-LGPL-2.1-or-later LICENSE-GPL-2.0-or-later "$stage/"
archive="build/dist/expclient-$version-$target.lha"
rm -f "$archive"
(cd "build/stage-$target" && lha aq "../../$archive" expclient >/dev/null)
ls -l "$archive"
echo "PASS $archive"
