# 3. Keep the DSL as the authoritative architecture source

Date: 2026-10-07

## Status

Accepted

## Context

Structurizr Local can write `workspace.json` containing parsed model data and interactive
diagram layout state. The same model is defined in `workspace.dsl`, and all committed views
use deterministic DSL definitions or exporter layout. Committing both representations
creates a stale-copy risk and makes architecture changes difficult to review.

Filtered views cannot inherit an automatic layout from their base view. Their hidden base
views therefore omit `autoLayout`; exporters can lay them out, while any interactive local
layout remains workstation state.

## Decision

Treat `workspace.dsl`, its imported documentation and ADRs, and the code diagrams in
`diagrams/` as the authoritative architecture sources. Keep the code diagrams local to
the workspace so they can be loaded without an external rendering service. Do not commit
`docs/architecture/workspace.json` or Structurizr Local's `.structurizr` directory.

## Consequences

The model can be recreated and validated from a clean checkout without generated state.
Interactive layout changes are local and disposable. Any layout that must be reproducible
in documentation or CI should be produced by an exporter or represented directly in DSL
rather than relying on committed JSON state.
