# Downloads the prebuilt Folio Studio for this checkout's version from the GitHub release, and adds it to the
# desktop and the Start menu. Run again after updating Folio to get the matching Studio.
#
# -Zip installs from a zip already on disk, and -Into puts the install and its shortcuts in one folder
# instead of the usual places, for trying this out.

param([string]$Zip = '', [string]$Into = '')

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -Raw (Join-Path $root 'Folio.uplugin') | ConvertFrom-Json).VersionName
$asset = "FolioStudio_${version}_Win64.zip"
$url = "https://github.com/Fogspire/Folio/releases/download/v$version/$asset"
$install = if ($Into) { Join-Path $Into 'Folio Studio' } else { Join-Path $env:LOCALAPPDATA 'Programs\Folio Studio' }
$download = if ($Zip) { $Zip } else { Join-Path $env:TEMP $asset }

if (-not $Zip) {
	Write-Host "Downloading Folio Studio $version..."
	try {
		Invoke-WebRequest -Uri $url -OutFile $download -UseBasicParsing
	} catch {
		Write-Host "Could not download $url"
		Write-Host "There may be no Folio Studio for $version on the releases page yet. To build it yourself, run ./scripts/studio.sh shortcut from Git Bash, which needs Node."
		exit 1
	}
}

# Studio must be closed, or its files cannot be replaced.
if (Get-Process -Name 'Folio Studio' -ErrorAction SilentlyContinue) {
	Write-Host 'Close Folio Studio, then run this again.'
	exit 1
}
if (Test-Path $install) { Remove-Item -Recurse -Force $install }
Expand-Archive -Path $download -DestinationPath $install
if (-not $Zip) { Remove-Item $download }

$exe = Join-Path $install 'Folio Studio.exe'
$shell = New-Object -ComObject WScript.Shell
$places = if ($Into) { @($Into) } else { @([Environment]::GetFolderPath('Desktop'), (Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs')) }
foreach ($place in $places) {
	$link = $shell.CreateShortcut((Join-Path $place 'Folio Studio.lnk'))
	$link.TargetPath = $exe
	$link.WorkingDirectory = $install
	$link.Description = 'Folio Studio'
	$link.Save()
}
Write-Host "Installed Folio Studio $version in $install, with shortcuts in $($places -join ' and ')."
