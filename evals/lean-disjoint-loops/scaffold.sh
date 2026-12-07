#!/bin/bash
# Builds the sample repository and provides its pinned Lean toolchain.
set -euo pipefail
case_dir=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=evals/lib/fixture.sh
source "$case_dir/../lib/fixture.sh"
build_repository "$case_dir/commits"
template="$case_dir/../../skills/formal-verify/examples/lean-template"
mkdir -p lean
cp "$template/lakefile.toml" "$template/lake-manifest.json" "$template/lean-toolchain" lean/
provide_tools lean
