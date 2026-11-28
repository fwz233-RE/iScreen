param(
    [switch]$Unregister
)
$ErrorActionPreference = 'Stop'
$manifest = Join-Path $PSScriptRoot 'AppxManifest.xml'

if ($Unregister) {
    Get-AppxPackage -Name 'TuyaOpen.iScreenDesktop' -ErrorAction SilentlyContinue | Remove-AppxPackage
    Write-Output 'Removed Sparse MSIX package identity TuyaOpen.iScreenDesktop.'
    exit 0
}

if (-not (Test-Path $manifest)) {
    throw "AppxManifest.xml not found at $manifest"
}

Add-AppxPackage -Register $manifest -ExternalLocation $PSScriptRoot
Write-Output 'Registered Sparse MSIX identity for iScreen. Grant notification listener access in ms-settings:privacy-notifications if prompted.'
