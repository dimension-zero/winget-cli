# Contributor Architecture Documentation

This directory contains contributor-facing documentation describing how
the Windows Package Manager is structured internally. It is intended for
developers contributing to the codebase, not for end users.

For end-user and administrator documentation, see:

- [Developer setup](../Developing.md) — build environment and toolchain
- [User settings reference](../Settings.md) — full `settings.json` schema
- [Command reference](./windows/package-manager/winget/) — `winget` CLI
- [Manifest reference](./windows/package-manager/package/manifest.md) — YAML manifest schema
- [Group Policy reference](./windows/package-manager/package/windows-package-manager-policies.md)
- [Feature specifications](./specs/) — design specs for new features

## Documents in this directory

| Document | Scope |
|---|---|
| [Architecture.md](./Architecture.md) | Project layering, source/package abstractions, workflow engine, COM surface, threading, REST API shape |
| [Configuration.md](./Configuration.md) | Configuration precedence (policy → admin → user), admin settings file, DSC system overview |
| [Data.md](./Data.md) | Storage layout, SQLite databases, manifest cache, registry data sources |

These documents describe design intent and structural shape. They
deliberately avoid line numbers, exact field enumerations, and
version-pinned details that would rot quickly. The source of truth for
specifics is always the code; these documents exist to orient new
contributors to the design.
