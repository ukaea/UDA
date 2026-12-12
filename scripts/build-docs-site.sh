#!/usr/bin/env bash
# Build the published documentation site: the main branch at the site root and the develop
# branch under <baseurl>/develop/, ready to upload as one GitHub Pages artifact.
#
#   bash scripts/build-docs-site.sh structurizr.war output-dir main-checkout develop-checkout
#
# Each side is built with its own checkout's scripts/build-docs.sh when it has one. A checkout
# that predates that script (main, before the first release with the C4 tooling) gets a plain
# Jekyll build of its docs/ instead. A failing build fails the whole script, so a half site is
# never published. The develop side is built with an extra Jekyll config that moves it under
# /develop, points "edit this page" at the develop branch, and turns on the preview banner and
# the noindex tag (see docs/_includes/header_custom.html and head_custom.html).
set -euo pipefail

if [[ $# -ne 4 ]]; then
    echo "Usage: bash scripts/build-docs-site.sh structurizr.war output-dir main-checkout develop-checkout" >&2
    exit 2
fi

absolute() { (cd -- "$1" && pwd); }
war=$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
mkdir -p -- "$2"
output=$(absolute "$2")
main_src=$(absolute "$3")
develop_src=$(absolute "$4")

base=$(ruby -ryaml -e 'print YAML.load_file(ARGV[0]).fetch("baseurl")' "$develop_src/docs/_config.yml")
tmp=$(mktemp -d "${TMPDIR:-/tmp}/uda-docs-site.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
extra=$tmp/develop.yml
cat > "$extra" <<YAML
baseurl: ${base}/develop
gh_edit_branch: develop
docs_preview: true
docs_release_url: ${base}/
YAML

build_side() { # source-checkout destination [extra-config]
    local src=$1 dest=$2 config=${3:-}
    if [[ -f "$src/scripts/build-docs.sh" ]]; then
        echo "== $src: scripts/build-docs.sh"
        # Install this side's own gems first, so it never borrows another checkout's Gemfile.
        (cd -- "$src/docs" && bundle install --quiet)
        if [[ -n "$config" ]]; then
            DOCS_EXTRA_CONFIG=$config bash "$src/scripts/build-docs.sh" "$war" "$dest"
        else
            env -u DOCS_EXTRA_CONFIG bash "$src/scripts/build-docs.sh" "$war" "$dest"
        fi
    else
        echo "== $src: no scripts/build-docs.sh, plain Jekyll build"
        (
            cd -- "$src/docs"
            bundle install --quiet
            bundle exec jekyll build --config "_config.yml${config:+,$config}" --destination "$dest"
        )
    fi
}

# Main first: Jekyll empties its destination, so the develop build goes in afterwards.
build_side "$main_src" "$output"
if [[ -e "$output/develop" ]]; then
    echo "The main site already has a develop/ directory; refusing to overwrite it" >&2
    exit 1
fi
build_side "$develop_src" "$output/develop" "$extra"
echo "Built $output (main at /, develop at /develop/)"
