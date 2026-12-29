#!/usr/bin/env bash
set -euo pipefail

# package.blood also pins dispatch for developers invoking blood directly.
version=$(awk -F '"' '/^[[:space:]]*toolchain: "[0-9]+\.[0-9]+\.[0-9]+"[[:space:]]*$/ { print $2 }' package.blood)
if [[ ! $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo 'package.blood must declare one Blood toolchain version' >&2
    exit 1
fi

installer=$(mktemp)
trap 'rm -f "$installer"' EXIT
curl -fsSL -o "$installer" "https://github.com/anomalyco/blood/raw/refs/tags/v${version}/tools/install/install.sh"
sh "$installer" --version "$version"
if [[ -n ${GITHUB_PATH:-} ]]; then
    printf '%s\n' "${BLOOD_HOME:-$HOME/.blood}/bin" >> "$GITHUB_PATH"
fi
