<#
.SYNOPSIS
    Automates the restore, build, and clean process for the winget-cli solution.
.PARAMETER Debug
    If specified, builds/cleans the Debug configuration.
.PARAMETER Release
    If specified, builds/cleans the Release configuration.
.PARAMETER Platform
    The platform architecture to target (e.g., x64, x86). Default is x64.
.PARAMETER VSVersion
    The Visual Studio major version to use (e.g. 17 for VS 2022, 18 for VS 2026). Default is latest.
.PARAMETER Force
    If specified, performs a clean step first, then builds (subsumes -Clean).
.PARAMETER Clean
    If specified, cleans the output target files. If neither -Debug nor -Release is provided, cleans both configurations.
#>
param(
    [switch]$Debug,
    [switch]$Release,
    [string]$Platform = "x64",
    [string]$VSVersion = "",
    [switch]$Force,
    [switch]$Clean
)

$ErrorActionPreference = "Continue"

if ($Debug -and $Release) {
    Write-Error "Cannot specify both -Debug and -Release flags simultaneously."
    Exit 1
}

# Resolve Configuration
$Configuration = "Release"
if ($Debug) {
    $Configuration = "Debug"
}

# Resolve list of configurations to clean (in case Clean is requested)
$configsToClean = @()
if ($Clean) {
    if ($Debug) { $configsToClean += "Debug" }
    if ($Release) { $configsToClean += "Release" }
    if ($configsToClean.Count -eq 0) {
        $configsToClean = @("Release", "Debug")
    }
}

# --- RECITALS SECTION ---
Write-Host "--------------------------------------------------" -ForegroundColor Cyan
Write-Host "                    RECITALS                      " -ForegroundColor Cyan
Write-Host "--------------------------------------------------" -ForegroundColor Cyan
Write-Host "Parameters explicitly specified:"
if ($PSBoundParameters.Count -gt 0) {
    foreach ($key in $PSBoundParameters.Keys) {
        Write-Host "  -$key : $($PSBoundParameters[$key])" -ForegroundColor Green
    }
} else {
    Write-Host "  (None - running with default configuration)" -ForegroundColor Gray
}

Write-Host "`nEffective configurations and defaults:"
$configOrigin = if ($PSBoundParameters.ContainsKey('Debug') -or $PSBoundParameters.ContainsKey('Release')) { "User Specified" } else { "Default" }
Write-Host "  Configuration  : $Configuration ($configOrigin)"
$platformOrigin = if ($PSBoundParameters.ContainsKey('Platform')) { "User Specified" } else { "Default" }
Write-Host "  Platform       : $Platform ($platformOrigin)"
$vsOrigin = if ($PSBoundParameters.ContainsKey('VSVersion')) { "User Specified" } else { "Auto-select" }
Write-Host "  VS Version     : $(if ($VSVersion) { $VSVersion } else { 'Latest installed' }) ($vsOrigin)"
Write-Host "  Force Rebuild  : $(if ($Force) { 'Yes' } else { 'No' })"
Write-Host "  Clean Target   : $(if ($Clean) { 'Yes' } else { 'No' })"

Write-Host "`nPlanned actions:"
if ($Clean) {
    if ($configsToClean.Count -eq 2) {
        Write-Host "  -> Clean BOTH Release and Debug configurations." -ForegroundColor Yellow
    } else {
        Write-Host "  -> Clean the $Configuration configuration." -ForegroundColor Yellow
    }
} else {
    $forceMsg = if ($Force) { "perform a CLEAN step first, then " } else { "" }
    Write-Host "  -> Will ${forceMsg}BUILD the $Configuration configuration targeting $Platform." -ForegroundColor Yellow
}
Write-Host "--------------------------------------------------`n" -ForegroundColor Cyan
# ------------------------

Write-Host "=== winget-cli Local Build Automation & Analysis ===" -ForegroundColor Cyan

# 1. Locate Visual Studio Path and MSBuild using vswhere
Write-Host "Locating Visual Studio installation..."
$vswherePath = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswherePath)) {
    Write-Error "Visual Studio Installer (vswhere.exe) not found at '$vswherePath'. Please ensure Visual Studio is installed."
    Exit 1
}

$versionRange = if ($VSVersion -eq "17") { "[17.0,18.0)" } elseif ($VSVersion -eq "18") { "[18.0,19.0)" } else { "" }

$vsPath = if ([string]::IsNullOrEmpty($versionRange)) {
    & $vswherePath -latest -requires Microsoft.Component.MSBuild -property installationPath
} else {
    & $vswherePath -version $versionRange -requires Microsoft.Component.MSBuild -property installationPath
}

if (-not $vsPath) {
    Write-Error "Could not find a matching Visual Studio installation."
    Exit 1
}
$vsPath = $vsPath.Trim()

$msbuildPath = if ([string]::IsNullOrEmpty($versionRange)) {
    & $vswherePath -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe
} else {
    & $vswherePath -version $versionRange -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe
}

if (-not $msbuildPath) {
    Write-Error "Could not find MSBuild.exe."
    Exit 1
}
$msbuildPath = ($msbuildPath | Select-Object -First 1).Trim()

Write-Host "Using Visual Studio: $vsPath" -ForegroundColor Green
Write-Host "Using MSBuild: $msbuildPath" -ForegroundColor Green

# 2. Handle Clean Command
if ($Clean) {
    foreach ($config in $configsToClean) {
        Write-Host "`nCleaning build output for configuration: $config | $Platform..." -ForegroundColor Yellow
        $cleanArgs = @("src\AppInstallerCLI.sln", "-target:Clean", "-property:Configuration=$config", "-property:Platform=$Platform")
        & $msbuildPath $cleanArgs
    }
    Write-Host "`nClean completed successfully!" -ForegroundColor Green
    Exit 0
}

# 3. Check and Apply vcpkg Integration
$vcpkgExe = Join-Path $vsPath "VC\vcpkg\vcpkg.exe"
if (-not (Test-Path $vcpkgExe)) {
    # Fallback search under vsPath
    $foundVcpkg = Get-ChildItem -Path $vsPath -Filter "vcpkg.exe" -Recurse -Depth 4 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($foundVcpkg) { $vcpkgExe = $foundVcpkg.FullName }
}

if (Test-Path $vcpkgExe) {
    Write-Host "Integrating vcpkg from: $vcpkgExe" -ForegroundColor Yellow
    & $vcpkgExe integrate install
} else {
    Write-Host "vcpkg.exe not found in Visual Studio directory. Ensure it is integrated manually." -ForegroundColor Gray
}

# 4. Detect MSVC Toolsets and find latest version with Spectre libraries
Write-Host "Checking for installed C++ toolsets with Spectre libraries..."
$msvcRoot = Join-Path $vsPath "VC\Tools\MSVC"
$selectedToolset = $null

if (Test-Path $msvcRoot) {
    $toolsets = Get-ChildItem -Path $msvcRoot -Directory | Sort-Object Name -Descending
    foreach ($t in $toolsets) {
        $spectreLibPath = Join-Path $t.FullName "lib\spectre"
        if (Test-Path $spectreLibPath) {
            $selectedToolset = $t.Name
            break
        }
    }
}

# 5. Handle Force Clean (Subsumes -Clean)
if ($Force) {
    Write-Host "`n-Force specified: cleaning build output for configuration: $Configuration | $Platform first..." -ForegroundColor Yellow
    $cleanArgs = @("src\AppInstallerCLI.sln", "-target:Clean", "-property:Configuration=$Configuration", "-property:Platform=$Platform")
    & $msbuildPath $cleanArgs
}

# 6. Construct MSBuild Arguments
$msbuildArgs = @("src\AppInstallerCLI.sln", "-target:Build", "-property:Configuration=$Configuration", "-property:Platform=$Platform", "-property:PreferredToolArchitecture=x64")

if ($selectedToolset) {
    Write-Host "Automatically selected Spectre-aligned toolset version: $selectedToolset" -ForegroundColor Green
    $msbuildArgs += "-property:VCToolsVersion=$selectedToolset"
} else {
    Write-Host "WARNING: No toolset with 'lib\spectre' libraries was found in $msvcRoot." -ForegroundColor Yellow
}

# 7. Download nuget.exe if missing
$nugetExe = Join-Path $PSScriptRoot "src\nuget.exe"
if (-not (Test-Path $nugetExe)) {
    Write-Host "Downloading nuget.exe for native C++ package restores..." -ForegroundColor Yellow
    Invoke-WebRequest -Uri https://dist.nuget.org/win-x86-commandline/latest/nuget.exe -OutFile $nugetExe
}

# 8. Restore NuGet Packages
Write-Host "Restoring NuGet packages..." -ForegroundColor Yellow
& $nugetExe restore src\AppInstallerCLI.sln
& dotnet restore src\AppInstallerCLI.sln
Write-Host "NuGet package restore completed." -ForegroundColor Green

# 9. Build Solution and Capture Output
$logFile = Join-Path $PSScriptRoot "build.log"
# Clear file handles safely to avoid locks
if (Test-Path $logFile) {
    Try {
        Remove-Item $logFile -ErrorAction Stop
    } Catch {
        # Suffix log file if it's locked by another process
        $logFile = Join-Path $PSScriptRoot "build_$(Get-Date -Format 'HHmmss').log"
    }
}

Write-Host "Building solution... Output is written to '$logFile'" -ForegroundColor Yellow

# Execute MSBuild and Tee output
& $msbuildPath $msbuildArgs | Tee-Object -FilePath $logFile

$buildExitCode = $LASTEXITCODE

# 10. Analyze Log Output
Write-Host "`n=== Analyzing Build Log ===" -ForegroundColor Cyan

if (-not (Test-Path $logFile)) {
    Write-Error "build.log was not generated."
    Exit 1
}

$errors = Get-Content $logFile | Where-Object { $_ -match ":\s*error\s+\w+:" -or $_ -match ":\s*error\s*:" }
$warnings = Get-Content $logFile | Where-Object { $_ -match ":\s*warning\s+\w+:" -or $_ -match ":\s*warning\s*:" }

if ($errors.Count -gt 0) {
    Write-Host "`n[x] Build FAILED with $($errors.Count) error(s) and $($warnings.Count) warning(s)." -ForegroundColor Red
    Write-Host "`nList of Errors:" -ForegroundColor Yellow
    foreach ($err in $errors) {
        Write-Host "  $err" -ForegroundColor Red
    }

    # Check if Spectre mitigation libraries are missing
    $hasSpectreError = $errors | Where-Object { $_ -match "MSB8040" }
    if ($hasSpectreError) {
        Write-Host "`n[!] Detected missing Spectre-mitigated C++ libraries for this Visual Studio instance." -ForegroundColor Red
        $selection = Read-Host "Would you like to open the Visual Studio Installer to automatically modify this instance and add them? (Y/N)"
        if ($selection -eq 'Y' -or $selection -eq 'y') {
            Write-Host "Launching Visual Studio Installer..." -ForegroundColor Yellow
            $vsInstallerPath = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vs_installer.exe"
            Start-Process -FilePath $vsInstallerPath -ArgumentList "modify --installPath `"$vsPath`"" -Wait
            Write-Host "Please modify the instance, install the Spectre component, and then re-run Build.ps1." -ForegroundColor Green
            Exit $buildExitCode
        }
    }
    
    Write-Host "`nSuggested Next Steps:" -ForegroundColor Cyan
    Write-Host "  1. If MSBuild indicates missing NuGet/vcpkg headers, verify that the vcpkg integration and nuget restores ran successfully."
    Write-Host "  2. Ensure you have the required C++ desktop development workload installed in Visual Studio."
    Write-Host "  3. Check the full log file at: $logFile for detailed diagnostic output."
    Exit $buildExitCode
}
else {
    Write-Host "`n[v] Build succeeded with $($warnings.Count) warning(s)." -ForegroundColor Green
    
    if ($warnings.Count -gt 0) {
        Write-Host "`nList of Warnings:" -ForegroundColor Yellow
        foreach ($warn in $warnings) {
            Write-Host "  $warn" -ForegroundColor Gray
        }
    }

    Write-Host "`nSuggested Next Steps:" -ForegroundColor Cyan
    Write-Host "  1. You can find the compiled executable at: src\$Platform\$Configuration\winget.exe (or wingetdev.exe)"
    Write-Host "  2. Run the executable to test your new '--extended' search functionality:"
    Write-Host "     .\src\$Platform\$Configuration\winget.exe search Codex --extended"
}
