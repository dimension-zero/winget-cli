# Data Architecture

This document describes where the Windows Package Manager stores its
data on disk and in the registry: the file-system layout, the SQLite
databases and their roles, the manifest cache, and the registry
sources consulted to populate the installed-package catalog.

## Storage roots

The tool runs in two distribution contexts that influence storage
paths.

In the **unpackaged context** (when running as a standalone
executable), data is rooted under the user's local app data
directory, with system-wide settings under `%PROGRAMDATA%`:

| Purpose | Root |
|---|---|
| Settings | `%LOCALAPPDATA%\Microsoft\WinGet\Settings\…` |
| Local state | `%LOCALAPPDATA%\Microsoft\WinGet\State\…` |
| Temporary files and logs | `%TEMP%\WinGet\…` |
| Secure (administrator) settings | `%PROGRAMDATA%\Microsoft\WinGet\{UserSID}\…` |

In the **packaged context** (when running as the MSIX-installed
package), state lives under the package's `ApplicationData.LocalFolder`
instead. Code paths use `Runtime::GetPathTo(Runtime::PathName::…)` to
abstract over the difference; the helper resolves to the correct
root based on the current context.

Portable packages and fonts are installed into per-scope locations
under `%LOCALAPPDATA%\Microsoft\WinGet\Packages` (user) or
`%ProgramFiles%\WinGet\Packages` (machine), with symlinks under a
parallel `Links` directory. The portable user and machine roots
are overrideable via the `installBehavior.portablePackage…Root`
keys in `settings.json`.

## SQLite databases

The package manager maintains several SQLite databases for distinct
purposes. Each uses a versioned, migratable schema and is opened in
write-ahead-logging mode for concurrency.

| Database | Purpose |
|---|---|
| `installed.db` | Per-source tracking catalog of packages installed from that source |
| `pinning.db` | User-defined version pins (block upgrade, gate to a range, mark as already pinned in manifest) |
| `config.db` | History of applied DSC configuration sets and their unit-level status |
| `index.db` | Pre-indexed package catalog downloaded from a source (one per registered pre-indexed source) |
| Checkpoint database | Transient state for resumable operations (install resume, in-progress DSC apply) |

Each database has its own schema directory under
`src/AppInstallerRepositoryCore/Microsoft/Schema/` (for repository
data) or `src/Microsoft.Management.Configuration/Database/Schema/`
(for configuration history). New schema versions are added without
breaking older databases: opening an older file triggers an in-place
migration.

When `installed.db` is opened and found corrupt, the file is renamed
to `installed-corrupted.db` and a new empty database is created. This
prevents a corrupted local cache from blocking package operations;
the catalog will be repopulated from subsequent source updates.

### Pre-indexed source format

A pre-indexed source is distributed as an MSIX package containing an
`index.db` file. When a source is added or refreshed, the client
checks the `x-ms-meta-sourceversion` HTTP header to determine whether
the cached copy is current; if not, the MSIX is downloaded and the
`index.db` is extracted into the local state directory for that
source.

The SQLite index has evolved through two major schema generations:

- **V1** — a normalised design with separate tables for IDs, names,
  monikers, versions, channels, and a central `manifest` table that
  joins them. Full-text search is provided by a SQLite FTS virtual
  table.
- **V2** — a denormalised `packages` table with the most-queried
  columns inlined (id, name, moniker, latest version, ARP version
  range), surrounded by satellite tables for one-to-many fields
  (tags, commands, MSIX package family names, MSI product codes,
  MSI upgrade codes). The denormalised layout improves cache
  locality for the common search-then-fetch path.

Both schemas support the same external `ISource` interface, so the
choice of schema is transparent to consumers.

### Pinning

The `pin` table records user-defined version constraints. Each row
identifies a package by ID and source, and carries a pin type and an
optional version range:

| Pin type | Behaviour |
|---|---|
| `PinnedByManifest` | The manifest itself requested explicit-upgrade-only |
| `Pinning` | Excluded from `upgrade --all`; individual upgrades still allowed |
| `Gating` | Allowed to upgrade, but only within a specified version range |
| `Blocking` | All upgrades blocked |

The pin state evaluator caches results to avoid repeated database
lookups during a single upgrade-all pass.

## Flat-file storage

Several stores are kept as flat files rather than SQLite databases.

`settings.json` is the user settings file documented in
[Settings.md](../Settings.md). A backup copy
(`settings.json.backup`) is written before each save.

`admin_settings` is the administrator-controlled settings file (YAML)
described in [Configuration.md](./Configuration.md). NTFS ACLs
restrict writes to administrators, and a SHA-256 integrity hash is
stored alongside.

`sources_metadata` records the last-update time and version for each
registered source. `user_sources` records the set of user-added
sources. The REST `/information` cache is stored in
`rest_information` and is encrypted at rest via DPAPI.

## Manifest cache

Manifest files referenced by the SQLite index are not stored in the
database itself; they are downloaded on demand and cached on disk
under `%TEMP%\cache\…`. The cache is keyed by source schema version
(V1 vs V2) and by content type (full manifest, package-version-data
fragment, icon).

Cache hits re-verify the file's SHA-256 against the index before use,
guarding against tampering or partial writes. Cache misses fetch
from the remote source with a small retry budget. Eviction is
governed by age, total cache size, and file count; the oldest files
are removed first.

## Registry data sources

The installed-package catalog is populated by reading two registry
locations:

### Add/Remove Programs (ARP)

The Windows Add/Remove Programs registry — three keys covering
user-scope, machine-scope 64-bit, and machine-scope 32-bit-on-x64
installs — is read to enumerate installed software:

- `HKEY_CURRENT_USER\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall`
- `HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall` (64-bit view)
- `HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall` (32-bit view)

For each subkey, the standard ARP values are read: display name and
publisher, version (preferring `DisplayVersion` over the numeric
`Version`), install location, language, uninstall command, MSI
indicator, and so on. Entries marked `SystemComponent` are excluded
from user-facing output but tracked internally.

### MSI upgrade-code mapping

For MSI packages, the relationship between `ProductCode` and
`UpgradeCode` is read from:

```
HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\
    Installer\UpgradeCodes
```

The key is keyed by packed (byte-reversed) GUID. The read code
unpacks the registry key name into a standard GUID for matching
against manifest declarations.

## Install pipeline data flow

```
User: winget install Publisher.Package

  ExecutionContext created from parsed args
        │
        ▼
  CompositeSource opens installed + remote sources
        │
        ▼
  Search returns matching IPackage; manifest fetched (cache or remote)
        │
        ▼
  Installer selected from manifest based on architecture, scope, locale
        │
        ▼
  Download path created under %TEMP%\WinGet\{PackageId}.{Version}\
        │
        ▼
  Installer downloaded; SHA-256 verified streamingly during write
        │
        ▼
  MSIX signature hash extracted and compared (MSIX only)
        │
        ▼
  Mark-of-the-Web stamped on downloaded file
        │
        ▼
  File renamed to a safe name with the correct extension
        │
        ▼
  Installer executed via the type-specific handler
   (ShellExecute / MsiInstallProduct / DeploymentManager / file copy + symlinks)
        │
        ▼
  installed.db updated with new version and timestamp
```

## Source-update data flow

```
winget source update
        │
        ▼
  PreIndexedPackageSourceFactory::UpdateBeforeOpen
        │
        ▼
  HTTP HEAD → x-ms-meta-sourceversion
   compared to cached version in sources_metadata
        │
   newer?
        ▼
  HTTP GET source.msix → %TEMP%
  SHA-256 verified if pinned
        │
        ▼
  MSIX extracted; Public\index.db → {LocalState}\{source-id}\index.db
        │
        ▼
  sources_metadata updated with new version and timestamp
        │
        ▼
  SQLiteIndexSource opened against the new index.db
```

## Retention

Log files are rotated based on age, total size, and file count, with
the oldest files removed first.

Checkpoint state persists until the operation it describes completes
or is explicitly cleared. The maximum number of resume attempts is
governed by `installBehavior.maxResumes` in `settings.json`.

The manifest cache uses the same age/size/count policy as logs,
applied on access.

The REST `/information` cache TTL is driven by the source's
`Cache-Control` response header; entries past their expiry are
discarded on next read.

The local `installed.db` persists indefinitely; corruption recovery
(rename + recreate) is the only automatic removal path.
