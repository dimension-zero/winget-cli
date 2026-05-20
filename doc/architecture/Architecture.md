# Architecture

This document describes the overall structure of the Windows Package
Manager codebase: how the projects are layered, how the main
abstractions fit together, and how a typical command flows through the
system. It is intended to orient contributors to the design; for
detailed APIs, refer to the source.

## Project layering

The solution at `src/AppInstallerCLI.sln` is organised as a strict
downward dependency hierarchy. Each tier depends only on tiers below
it; there are no circular dependencies between projects.

```
winget.exe                              (entry executable)
  └─ WindowsPackageManager.dll          (C entry points; multiplexer)
      ├─ AppInstallerCLICore.lib        (commands, workflows, execution)
      │   ├─ AppInstallerRepositoryCore.lib  (sources, search, indexes)
      │   └─ AppInstallerCommonCore.lib      (manifests, download, MSIX)
      │       └─ AppInstallerSharedLib.lib   (strings, versions, logging)
      └─ Microsoft.Management.Deployment.dll (WinRT projection)

Microsoft.Management.Deployment.OutOfProc.dll  (proxy/stub for COM server)
WinGetServer.exe                               (out-of-process COM host)
Microsoft.Management.Configuration.dll         (DSC configuration API)
```

Headers intended for cross-project use live under each project's
`Public/` subdirectory. The `winget` namespace within `Public/winget/`
contains the modern (post-1.0) public types; older types remain in the
top-level `AppInstaller` namespace.

## Source abstraction

A package source — local index, REST endpoint, MSIX bundle of installed
apps, etc. — is represented by `ISource`, defined in
`src/AppInstallerRepositoryCore/ISource.h`. The interface separates
discovery from connection: an `ISourceReference` represents a
registered but unopened source, and `Open()` returns a live `ISource`
that can be queried.

The two principal implementations are `RestSource` (for remote HTTP
catalogs) and `SQLiteIndexSource` (for the locally cached pre-indexed
catalog format used by the default winget and msstore sources).
`CompositeSource` aggregates an installed source with one or more
available sources, and is what most CLI commands see.

## Package model

Search results are returned as a collection of `IPackage` objects.
Each package may have multiple versions, retrieved by version key, and
each `IPackageVersion` can return its full `Manifest`. The
`ICompositePackage` type pairs an installed instance of a package with
the available remote versions, so a single result row can describe
"installed at 1.2, available at 1.4" without the caller needing to
correlate sources manually.

To avoid the overhead of RTTI in tight loops, downcasting between
concrete package types is done via `CastTo(IPackageType)` which returns
a `void*` keyed on a small enum, rather than `dynamic_cast`.

## Workflow engine

The CLI commands (`install`, `upgrade`, `search`, etc.) are built by
composing small, stateless `WorkflowTask` callables using overloaded
`operator<<`. A typical install pipeline looks like:

```cpp
context <<
    ReportExecutionStage(ExecutionStage::Discovery) <<
    OpenSource() <<
    SearchSourceForSingle() <<
    EnsureOneMatchFromSearchResult() <<
    GetManifestFromPackage() <<
    SelectInstaller() <<
    EnsureApplicableInstaller() <<
    DownloadInstaller() <<
    ExecuteInstaller();
```

Each task receives the shared `ExecutionContext` and may read or write
typed slots in it (parsed manifest, selected installer, downloaded
file path, and so on). If any task calls `Terminate(HRESULT)`, the
context is marked terminated and subsequent tasks become no-ops. This
gives early-exit semantics without exceptions.

For long-running operations like `install`, the `CheckpointManager`
serialises the workflow's progress to disk so that `install --resume`
can pick up after a reboot or interruption.

## Execution context

`ExecutionContext` is the carrier passed between workflow tasks. It is
built on a strongly-typed key-value map (`EnumBasedVariantMap<Data,
DataMapping>`) where each enum value maps to a specific C++ type.
Tasks set and retrieve typed slots without losing type information.

The context also carries:

- The `Reporter` — output abstraction for stdout, JSON, or silent modes
- Parsed `Args` — the user's command-line arguments
- Thread-local globals — telemetry, logging, settings
- Cancellation state — via `ICancellable` with a `CancelReason`

When a command processes multiple packages in one invocation (such as a
batch install from `--manifest`), each package runs in a `SubContext`
that inherits relevant args and data from its parent.

## CLI command structure

Commands are subclasses of `Command` (`src/AppInstallerCLICore/Command.h`).
Each command declares its arguments, its visibility, any
`ExperimentalFeature` gate, and any Group Policy `TogglePolicy` that
governs its availability. The root command dispatches based on the
first positional token; subcommands form a tree.

The `Argument` type carries the argument's name, alias, type, and
help text. The CLI command pages under
[`doc/windows/package-manager/winget/`](../windows/package-manager/winget/)
document the user-facing syntax.

## COM and WinRT surface

The Microsoft.Management.Deployment API exposes the package manager to
external callers (PowerShell, .NET, C++/WinRT clients). The IDL is at
`src/Microsoft.Management.Deployment/PackageManager.idl`. The full
COM API design is documented in the
[COM API specification](../specs/).

The principal type is `PackageManager`, which exposes async methods
returning `IAsyncOperationWithProgress<TResult, TProgress>`:

```
InstallPackageAsync(catalogPackage, installOptions)
UpgradePackageAsync(catalogPackage, installOptions)
UninstallPackageAsync(catalogPackage, uninstallOptions)
DownloadPackageAsync(catalogPackage, downloadOptions)
RepairPackageAsync(catalogPackage, repairOptions)
```

Each call is delegated to an `OrchestratorQueueItem` and enqueued in
the `ContextOrchestrator`.

## Threading and orchestration

The `ContextOrchestrator` (singleton, `src/AppInstallerCLICore/
ContextOrchestrator.h`) manages per-command-type queues. Each queue
has a configurable concurrency limit so that, for example, install
operations and downloads can proceed independently. Queue items move
through a small state machine: NotQueued → Queued → Running →
Cancelled / Completed.

COM methods are written as C++20 coroutines. Synchronous validation
(permission checks, argument parsing) runs on the calling thread before
`co_await winrt::resume_background()` switches execution to the thread
pool. Workflow tasks execute on MTA thread-pool threads.

Cancellation propagates through `IProgressCallback`. A cancel request
calls `Context::Terminate(HRESULT)` which prevents subsequent workflow
tasks from running; ongoing downloads observe the cancellation through
their progress callback and abort.

## Error handling

The codebase uses several complementary mechanisms:

- **WIL macros** (`THROW_HR`, `RETURN_IF_FAILED`, `LOG_IF_FAILED`) in
  the COM and download layers
- **Exceptions** (`wil::ResultException`, `winrt::hresult_error`)
  caught at well-defined boundaries (workflow steps, COM methods)
- **Context termination** for workflow-level failures that should halt
  the pipeline without unwinding
- **HRESULTs** returned from public C and COM APIs

The full error code catalogue is in
[`returnCodes.md`](../windows/package-manager/winget/returnCodes.md).
User-facing error messages are localised via
`AppInstaller::GetUserPresentableMessage(HRESULT)`.

## REST source protocol

REST sources implement a small HTTP API. Versioned strategy
implementations live under `src/AppInstallerRepositoryCore/Rest/Schema/`
so that new server-side schema versions can be supported without
breaking older deployments.

The three endpoints are:

| Endpoint | Method | Purpose |
|---|---|---|
| `/information` | GET | Source capabilities and supported schema versions |
| `/manifestSearch` | POST | Structured package search |
| `/packageManifests/{packageId}` | GET | Fetch a manifest by ID, optionally with version and channel query parameters |

Search requests serialise a `SearchRequest` (selectors, filters,
inclusions, result limit) to JSON; the response is an array of package
records each containing the published versions. The
`/information` response is cached locally with a TTL taken from the
server's `Cache-Control` header.

Authentication is negotiated via the `/information` response. When a
source requires Microsoft Entra ID, the client acquires a bearer token
through WAM/MSAL and adds an `Authorization: Bearer …` header to each
request. Azure Blob Storage backed sources additionally require an
`x-ms-version` header. Authentication mode (interactive, silent
preferred, silent only) is controlled by command-line arguments.

## Security

Installer integrity is enforced via SHA-256:

- Every manifest declares an `InstallerSha256` for each installer
- The downloaded file's hash is verified before execution
- MSIX packages additionally carry a `SignatureSha256` that is checked
  against the package's embedded signature
- Hash comparison uses a constant-time equality routine

Downloaded installers receive a Mark-of-the-Web stamp
(`Zone.Identifier` alternate data stream) before verification and have
it updated to reflect the source's trust level after verification.

Certificate pinning is supported for REST sources via
`CertificatePinningConfiguration` on the source's details. Pinning can
match on public key, subject, issuer, or position in the chain.

## Where to look in the code

| Topic | Key files |
|---|---|
| Command tree | `src/AppInstallerCLICore/Commands/` |
| Workflow tasks | `src/AppInstallerCLICore/Workflows/` |
| Execution context | `src/AppInstallerCLICore/ExecutionContext.h` |
| Orchestrator | `src/AppInstallerCLICore/ContextOrchestrator.h` |
| Source / package interfaces | `src/AppInstallerRepositoryCore/ISource.h`, `Public/winget/RepositorySearch.h` |
| SQLite index | `src/AppInstallerRepositoryCore/Microsoft/` |
| REST client | `src/AppInstallerRepositoryCore/Rest/` |
| Manifest model | `src/AppInstallerCommonCore/Public/winget/Manifest.h` |
| COM/WinRT projection | `src/Microsoft.Management.Deployment/` |
| Configuration (DSC) | `src/Microsoft.Management.Configuration/` |
