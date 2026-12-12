#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "Usage: bash scripts/build-docs.sh /path/to/structurizr.war [output-directory]" >&2
    exit 2
fi

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
structurizr=$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
output=${2:-"$root/docs/_site"}
mkdir -p -- "$output"
output=$(cd -- "$output" && pwd)
workspace="$root/docs/architecture/workspace.dsl"

java -jar "$structurizr" validate -workspace "$workspace"
# DOCS_EXTRA_CONFIG names a Jekyll config layered over docs/_config.yml (used for the develop preview).
config=_config.yml
if [[ -n "${DOCS_EXTRA_CONFIG:-}" ]]; then
    DOCS_EXTRA_CONFIG=$(cd -- "$(dirname -- "$DOCS_EXTRA_CONFIG")" && pwd)/$(basename -- "$DOCS_EXTRA_CONFIG")
    export DOCS_EXTRA_CONFIG
    config="_config.yml,$DOCS_EXTRA_CONFIG"
fi
(
    cd -- "$root/docs"
    bundle exec jekyll build --config "$config" --destination "$output"
)
java -jar "$structurizr" export -workspace "$workspace" -format static \
    -output "$output/architecture/model"

# Add navigation to the standalone explorer without changing its generated assets.
ruby - "$output/architecture/model/index.html" "$root/docs/_includes/c4-explorer-nav.html" <<'RUBY'
index_path, navigation_path = ARGV
page = File.read(index_path)
navigation = File.read(navigation_path)
abort "Structurizr export has no HTML body" unless page.sub!(/<body\b[^>]*>/i) { |body| "#{body}\n#{navigation}" }
File.write(index_path, page)
RUBY

ruby "$root/scripts/check-c4-docs.rb" "$output"
