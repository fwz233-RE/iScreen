$ErrorActionPreference = 'Stop'

$legacyVbs = Join-Path $PSScriptRoot 'launch.vbs'
if (Test-Path $legacyVbs) {
    Remove-Item -LiteralPath $legacyVbs -Force
}

$dotnet = 'dotnet'
if (-not (Get-Command $dotnet -ErrorAction SilentlyContinue)) {
    $candidate = 'C:\Program Files\dotnet\dotnet.exe'
    if (Test-Path $candidate) { $dotnet = $candidate }
    else { throw '.NET 8 SDK (dotnet) was not found.' }
}

$proj = Join-Path $PSScriptRoot 'iScreen.csproj'
$pubDir = Join-Path $PSScriptRoot '.build\publish'

& $dotnet publish $proj -c Release -r win-x64 -o $pubDir --nologo -v minimal
if ($LASTEXITCODE -ne 0) {
    throw "dotnet publish failed ($LASTEXITCODE)."
}

$publishedExe = Join-Path $pubDir 'iScreen.exe'
$targetExe = Join-Path $PSScriptRoot 'iScreen.exe'

Get-CimInstance Win32_Process -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -eq 'python.exe' -and $_.CommandLine -match 'desktop_worker\.py' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Get-Process iScreen -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 150

Copy-Item -LiteralPath $publishedExe -Destination $targetExe -Force
Write-Output "Built modern .NET 8 single-file executable: $targetExe"
