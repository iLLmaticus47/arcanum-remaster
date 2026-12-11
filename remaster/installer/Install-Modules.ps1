<#
.SYNOPSIS
  Run by the Arcanum Remaster setup: builds the restored content
  (modules\Arcanum.PATCH5) from the player's own module archives.
.DESCRIPTION
  Calls remaster\tools\modules\Build-ModulesMod.ps1 with -Install and writes
  everything it prints to build-modules.log next to this script. Exit code 0
  on success, 1 on failure.
#>
param(
    [Parameter(Mandatory)] [string] $GameDir
)

$ErrorActionPreference = 'Stop'
$log = Join-Path $PSScriptRoot 'build-modules.log'
$build = Join-Path $PSScriptRoot 'remaster\tools\modules\Build-ModulesMod.ps1'
$work = Join-Path $PSScriptRoot 'work'

"Arcanum Remaster: building the restored content from your game files."
"This takes a few minutes; game windows open and close on their own."
""

try {
    & $build -GameDir $GameDir -WorkDir $work -Install *>&1 | Tee-Object -FilePath $log
    # The intermediate files are only needed while building.
    if (Test-Path $work) { Remove-Item $work -Recurse -Force }
    $maps = Join-Path $GameDir 'vtconvert'
    if (Test-Path $maps) { Remove-Item $maps -Recurse -Force }
    exit 0
} catch {
    $_ | Out-String | Tee-Object -FilePath $log -Append
    exit 1
}
