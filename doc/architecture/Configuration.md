# Configuration

This document describes how the Windows Package Manager resolves
configuration: the precedence between Group Policy, administrator
settings, and user settings; how the administrator settings file is
structured; and the design of the Desired State Configuration (DSC)
subsystem.

For the full user `settings.json` schema, see
[Settings.md](../Settings.md). For the full list of Group Policy
values, see
[Group Policy reference](../windows/package-manager/package/windows-package-manager-policies.md).

## Precedence

Four layers contribute to the effective configuration applied at
runtime. Layers are evaluated highest-priority first; once a layer
specifies a value, lower layers are ignored for that setting.

```
Group Policy   (HKLM registry; managed by IT)
    ↓
Admin settings (admin-writable file under %PROGRAMDATA%)
    ↓
User settings  (per-user settings.json)
    ↓
Defaults       (compiled-in)
```

If Group Policy disables a feature, no administrator or user setting
can re-enable it. This is enforced by checking the relevant
`TogglePolicy` state before any administrator setting write and again
before the feature itself is invoked.

## User settings

User settings live in `settings.json` under the user's local app data
directory. The file is plain JSON with a schema reference at
`https://aka.ms/winget-settings.schema.json`. A backup
(`settings.json.backup`) is written before every save so a corrupt
edit can be recovered.

Users edit settings via `winget settings` (which opens the file in the
default editor), export them via `winget settings export`, or reset
them via `winget settings reset`.

The full settings reference is in [Settings.md](../Settings.md).

## Administrator settings

Settings that an administrator may need to enforce or disable across
all users on the machine live in a separate file:
`admin_settings` under
`%PROGRAMDATA%\Microsoft\WinGet\{UserSID}\settings\…`.

The file is YAML. NTFS ACLs restrict write access to administrators,
and a SHA-256 integrity hash is stored alongside to detect
out-of-band modification.

Administrator settings are toggled via elevated `winget settings`
invocations. The current administrator-controlled settings include
toggles for local manifest files, certificate pinning bypass,
installer hash override, local archive malware-scan bypass, proxy
command-line options, and a configurable default proxy.

The exact set of administrator settings evolves; see
`src/AppInstallerCommonCore/Public/winget/AdminSettings.h` for the
authoritative list.

## Group Policy

Group Policy values are read once at process start from
`HKEY_LOCAL_MACHINE\SOFTWARE\Policies\Microsoft\Windows\AppInstaller`
and cached for the process lifetime. The Group Policy layer
distinguishes three states for each toggle:

- **Enabled** — feature is on; cannot be overridden by lower layers
- **Disabled** — feature is off; cannot be re-enabled by lower layers
- **Not Configured** — administrator and user settings apply normally

Toggle policies cover the major feature switches (whether winget runs
at all, whether settings are accessible, whether experimental features
or specific sources are permitted, and so on). Value policies cover
non-boolean configuration like the source auto-update interval and
the default proxy URL.

Two of the value policies (`AdditionalSources` and `AllowedSources`)
are stored as subkeys rather than scalar values. Each subkey value is
a JSON object describing one source. The full schema and registry
layout are in
[Group Policy reference](../windows/package-manager/package/windows-package-manager-policies.md).

## Experimental features

Features that are still being developed are gated behind an
experimental-feature flag. The header
`src/AppInstallerCommonCore/Public/winget/ExperimentalFeature.h`
defines the enum. Each feature has:

- A public-facing name and a `settings.json` key
- A documentation link
- A visibility flag (some experimental features are deliberately
  hidden from `winget features` output)

A feature is considered enabled only if all of the following are true:

1. The compile-time feature-disabling flag is not set
2. Group Policy `EnableExperimentalFeatures` is not Disabled
3. The user has opted in via the corresponding `settings.json` key

Some experimental features depend on others; enabling a feature with
dependencies implicitly enables its prerequisites.

## DSC (Desired State Configuration)

The `winget configure` command applies declarative configuration sets
described as YAML files. Each set contains a list of units, each of
which invokes a PowerShell DSC v3 resource to bring some aspect of
the system into a desired state. The COM API is defined in the
[Configuration COM API spec](../specs/Configuration-COM-API.md); the
sections below describe the internal architecture.

### Configuration set and unit

A `ConfigurationSet` represents a complete configuration document. It
has an identifier, a name and origin (typically derived from the
filename), a state (Pending → InProgress → Completed), and an ordered
list of units. Sets are persisted to a SQLite history database so
that `winget configure list` and `winget configure show` can replay
the apply history.

A `ConfigurationUnit` is a single resource invocation. Each unit
specifies the DSC resource type, an identifier unique within the set,
any dependencies on other units (forming a DAG that determines apply
order), the resource-specific settings, and an intent (Assert, Inform,
or Apply).

### Processor

The `ConfigurationProcessor` owns the lifecycle of a configuration
operation. Its main methods are:

| Method | Purpose |
|---|---|
| `OpenConfigurationSet` | Parse a YAML file |
| `ApplySet` / `TestSet` | Apply or test an entire set |
| `ApplyUnit` / `TestUnit` | Apply or test one unit |
| `GetUnitSettings` | Read current system state for a unit |
| `GetConfigurationHistory` | Replay previously applied sets |
| `FindUnitProcessors` | Locate DSC modules for a set |

Each unit is dispatched to a `ConfigurationUnitProcessor` that wraps
the PowerShell module implementing the DSC resource. The processor
exposes `TestSettings`, `GetSettings`, and `ApplySettings` returning
result objects with reboot-required flags and detailed
diagnostics.

### Schema evolution

The configuration document schema has evolved through several minor
versions. Each schema version adds capability without breaking older
files: parameters and variables were added, group units were added,
processing-environment metadata was added. Version detection uses the
`properties.configurationVersion` field for early schemas and the
top-level `$schema` URI for newer ones. The authoritative parser
implementations live under
`src/Microsoft.Management.Configuration/ConfigurationSetParser_*.cpp`.

### Apply flow

```
ConfigurationProcessor::ApplySet(set)
    │
    ▼  for each unit in dependency order:
    FindUnitProcessor for unit.Type
    │
    ▼
    TestSettings()  →  already in desired state? skip.
    │
    ▼
    ApplySettings() →  invoke Set-TargetResource
    │
    ▼
    TestSettings()  →  verify state was reached
    │
    ▼
    Write result to history database
    │
    ▼
    Emit ConfigurationChange event to COM caller
```

Per-unit results record HRESULT, description, error source, and any
extended details. Failures of individual units do not by default
abort the set; the processor continues with units whose dependencies
are still satisfied.

### Security context

Each unit can declare the security context it should run in:

- **Current** — run at the caller's privilege level
- **Restricted** — run as a standard user with no administrator privileges
- **Elevated** — run with administrator privileges

This allows a single configuration set to mix elevated and unelevated
work without requiring the entire `winget configure` invocation to
run elevated.

## Source registration

Sources are registered with effective precedence:

1. **`AllowedSources` Group Policy** — if set, restricts the set of
   permitted sources to those listed; user-added sources are blocked
2. **`AdditionalSources` Group Policy** — appends IT-provisioned
   sources to whatever the user has configured
3. **User-added sources** — added via `winget source add`
4. **Predefined sources** — `winget`, `msstore`, and other built-ins

Each source carries trust level, an explicit/discoverable flag, a
priority (when the `SourcePriority` experimental feature is enabled),
and optional certificate-pinning configuration. The full source
record is documented in
`src/AppInstallerRepositoryCore/Public/winget/RepositorySource.h`.
