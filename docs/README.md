# Build the UDA documentation

## Quick check of the pages

To build only the Jekyll pages, without the architecture explorer, install the Ruby dependencies and build from
this directory. The theme is downloaded from GitHub, so the build needs network access.

```sh
bundle install
bundle exec jekyll build --destination /tmp/uda-site
```

## Full build with the architecture explorer

Install the Ruby dependencies with `bundle install` from this directory.
The architecture export uses the [Structurizr WAR](https://docs.structurizr.com/binaries)
and Java 21 or newer.

From the repository root, build and serve a preview under the configured `/UDA` base URL.

```sh
bash scripts/build-docs.sh /path/to/structurizr.war /tmp/uda-docs/UDA
python3 -m http.server 4000 --bind 127.0.0.1 --directory /tmp/uda-docs
```

Open <http://localhost:4000/UDA/> and follow **Architecture**. The build validates the
DSL, builds the Jekyll site, and exports the static explorer to `architecture/model/`
in the site output.

To inspect the workspace directly while editing the DSL, run
`docker compose -f compose.architecture.yml up structurizr-local` from the repository root
and open <http://localhost:8080>.

The **UDA documentation** workflow runs the combined build and checks the explorer
links on documentation pull requests. A push to `main` or `develop` publishes one Pages
site containing both: `main` at `/UDA/` (released documentation) and `develop` at
`/UDA/develop/` (a preview with a banner, `noindex`, and "Edit this page" pointing at
`develop`). Pages deploys a single artifact, so each publish rebuilds both branches
with `scripts/build-docs-site.sh`. To publish, set the repository's GitHub Pages source to
**GitHub Actions**; the `github-pages` environment must allow deployments from both
`main` and `develop`. A manual run publishes only with **Publish the built site to
GitHub Pages** selected.

To preview the develop variant locally, build with
`DOCS_EXTRA_CONFIG=/path/to/config.yml bash scripts/build-docs.sh ...`, where the extra
config sets `baseurl: /UDA/develop` and `docs_preview: true`, or run
`scripts/build-docs-site.sh` for the combined tree.
