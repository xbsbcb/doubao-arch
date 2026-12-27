#!/usr/bin/bash
# Exclude the packaging recipe, which itself contains the archive digest.
set -euo pipefail
cd "$(dirname "$0")/.."
ref=${1:-HEAD}
version=${2:-2.0.1}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
tree=$(git rev-parse --verify "$ref^{tree}")
mkdir -p build/releases
archive="build/releases/doubao-arch-$version.tar.gz"
git -c tar.umask=0022 archive --format=tar --mtime='2000-01-01T00:00:00Z' \
    --prefix="doubao-arch-$version/" "$tree" -- .gitignore LICENSE README.md app desktop dictionaries docs \
    protocols src tests tools packaging/*.json packaging/*.desktop packaging/*.service packaging/*.svg \
    packaging/*.conf packaging/doubao-arch |gzip -n -9 > "$archive"
sha256sum "$archive"
