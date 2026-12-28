# Safe to run offline. No installer is started, including on failure.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../scripts/setup-build-tools.ps1')

$fresh = Get-BuildToolsArguments ''
$expected = @('Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
              'Microsoft.VisualStudio.Component.Windows11SDK.26100',
              'Microsoft.VisualStudio.Component.VC.Llvm.Clang')
foreach ($component in $expected) {
    $index = [array]::IndexOf($fresh, $component)
    if ($index -lt 1 -or $fresh[$index - 1] -ne '--add') { throw "Missing $component" }
}
if ($fresh -notcontains '--wait' -or $fresh -contains 'modify' -or
    $fresh -contains '--quiet' -or $fresh -contains '--passive') {
    throw 'Fresh setup must wait for the visible Microsoft installer.'
}
$modify = Get-BuildToolsArguments 'C:\Program Files\BuildTools'
if ($modify[0] -ne 'modify' -or $modify -notcontains '"C:\Program Files\BuildTools"' -or
    $modify -notcontains 'VisualStudio.18.Stable') { throw 'Invalid existing installation arguments.' }
$bad = $false
try { Assert-BuildTools $PSCommandPath } catch { $bad = $_.Exception.Message -eq 'Unexpected Build Tools download.' }
if (-not $bad) { throw 'Untrusted content was not rejected.' }
Write-Output 'Build Tools setup checks passed.'
