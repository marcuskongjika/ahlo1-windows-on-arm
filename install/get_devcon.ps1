# SPDX-License-Identifier: MPL-2.0
# Gets the ARM64 devcon.exe from Microsoft's own Windows Driver Kit package. It is Microsoft's, so it cannot be in this repo.
# The Wi-Fi and speaker drivers need it. The download is big, but only this one file is kept.
$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue'
$url = 'https://api.nuget.org/v3-flatcontainer/microsoft.windows.wdk.arm64/10.0.28000.3231/microsoft.windows.wdk.arm64.10.0.28000.3231.nupkg'
$zip = "$env:TEMP\ahlo_wdk.zip"; $to = "$PSScriptRoot\devcon.exe"
try {
  Write-Host 'Downloading...'; Invoke-WebRequest $url -OutFile $zip -UseBasicParsing
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  $z = [IO.Compression.ZipFile]::OpenRead($zip)
  try {
    $e = @($z.Entries | Where-Object { $_.FullName -match '/arm64/devcon\.exe$' })[0]
    if (-not $e) { throw 'devcon.exe is not in the package' }
    [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $to, $true)
  } finally { $z.Dispose() }
  if ((Get-FileHash $to).Hash -ne 'D657D8CE2D21313CF83224D914D78F8B8C25A150E785067399B8949976B1391E') { Remove-Item $to; throw 'devcon.exe is not the version this was tested with' }
  Write-Host "DONE: $to" -ForegroundColor Green
} catch { Write-Host "FAILED: $_" -ForegroundColor Red; $failed = $true } finally { Remove-Item $zip -ErrorAction SilentlyContinue }
if ($failed) { exit 1 }
