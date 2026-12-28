# Interactive Microsoft setup. The bootstrapper, not the launcher, requests elevation and license acceptance.
[CmdletBinding()]
param([switch]$Install, [switch]$DownloadOnly)

$ErrorActionPreference = 'Stop'
$env:PSModulePath = Join-Path $PSHOME 'Modules'
[Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)
$pin = 'dea6ceb162acfebec31d8e3b64f9e6b03dd7383cc43352061ea8d55217a71129'

function Assert-BuildTools([string]$Path) {
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $pin) {
        throw 'Unexpected Build Tools download.'
    }
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    $version = [Diagnostics.FileVersionInfo]::GetVersionInfo($Path)
    if ($signature.Status -ne 'Valid' -or
        $signature.SignerCertificate.Subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)' -or
        $version.ProductName -ne 'Microsoft Visual Studio BuildTools' -or
        $version.FileMajorPart -ne 18) {
        throw 'Microsoft Build Tools signature or product check failed.'
    }
}

function Get-BuildToolsArguments([string]$Existing) {
    $options = @('--wait', '--add', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '--add', 'Microsoft.VisualStudio.Component.Windows11SDK.26100',
        '--add', 'Microsoft.VisualStudio.Component.VC.Llvm.Clang')
    if ($Existing) {
        if ($Existing.Contains('"') -or -not [IO.Path]::IsPathRooted($Existing)) {
            throw 'Invalid Microsoft Build Tools location.'
        }
        $options = @('modify', '--installPath', ('"' + $Existing.TrimEnd('\') + '"'),
            '--channelId', 'VisualStudio.18.Stable') + $options
    }
    return $options
}

if ($MyInvocation.InvocationName -eq '.') { return }
if ($Install -eq $DownloadOnly) { throw 'Choose installation or download verification.' }
$temp = [IO.Directory]::CreateDirectory((Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))))
$installer = Join-Path $temp.FullName 'vs_BuildTools.exe'
try {
    $url = "https://download.visualstudio.microsoft.com/download/pr/9c7f87fc-cb71-46b9-8031-d25fdb20ff5a/$pin/vs_BuildTools.exe"
    & "$env:SystemRoot\System32\curl.exe" --disable --silent --show-error --fail --location --proto '=https' --proto-redir '=https' --retry 2 --max-time 120 --max-filesize 16777216 --output $installer $url
    if ($LASTEXITCODE) { throw 'Could not download the Microsoft installer.' }
    $where = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $existing = ''
    if (Test-Path -LiteralPath $where) {
        $existing = & $where -products Microsoft.VisualStudio.Product.BuildTools -version '[18.0,19.0)' -latest -property installationPath
        if ($LASTEXITCODE) { throw 'Unable to check existing Microsoft installations.' }
    }
    $options = Get-BuildToolsArguments $existing
    Assert-BuildTools $installer
    if ($DownloadOnly) { Write-Output "Verified Microsoft Build Tools $pin"; exit 0 }
    $child = Start-Process -FilePath $installer -ArgumentList $options -WindowStyle Normal -Wait -PassThru
    exit $child.ExitCode
} finally {
    if (Test-Path -LiteralPath $installer) { Remove-Item -LiteralPath $installer }
    if ($temp.Exists -and -not $temp.GetFileSystemInfos().Length) { $temp.Delete() }
}
