# Creates a junction <ProjectDir>\Plugins\ParametricScenes -> the plugin folder in this repo.
# Manually changeable: -ProjectDir (path of the UE project folder with the .uproject).
# Checks:
#   - ProjectDir must exist and contain a *.uproject file, otherwise error and exit 1 (nothing is created).
#   - If <ProjectDir>\Plugins\ParametricScenes already exists:
#       junction to this repo's plugin folder -> "Already linked", exit 0;
#       junction to another place or a plain folder -> warning, exit 1 (nothing is deleted).
# Nothing is removed by this script.
param(
	[string]$ProjectDir = "D:\Unreal Projects\Parametric\ParametricScene"
)

$Target = (Resolve-Path (Join-Path $PSScriptRoot "..\Plugins\ParametricScenes")).Path
$PluginsDir = Join-Path $ProjectDir "Plugins"
$Link = Join-Path $PluginsDir "ParametricScenes"

if (-not (Test-Path -LiteralPath $ProjectDir -PathType Container)) {
	Write-Error "ProjectDir does not exist: $ProjectDir"
	exit 1
}
if (-not (Get-ChildItem -LiteralPath $ProjectDir -Filter *.uproject -File -ErrorAction SilentlyContinue)) {
	Write-Error "No *.uproject file in ProjectDir: $ProjectDir"
	exit 1
}

$Existing = Get-Item -LiteralPath $Link -Force -ErrorAction SilentlyContinue
if ($Existing) {
	$Linked = $null
	if ($Existing.LinkType -eq "Junction") {
		$Linked = (@($Existing.Target)[0]).TrimEnd('\')
	}
	if ($Linked -and ($Linked -ieq $Target.TrimEnd('\'))) {
		Write-Host "Already linked: $Link -> $Target"
		exit 0
	}
	if ($Linked) {
		Write-Warning "Junction already exists at $Link and points to another place: $Linked (expected $Target). Nothing changed; remove it manually if needed."
	} else {
		Write-Warning "A regular folder or file already exists at $Link. Nothing changed or deleted; move or remove it manually if needed."
	}
	exit 1
}

if (-not (Test-Path -LiteralPath $PluginsDir)) { New-Item -ItemType Directory -Path $PluginsDir | Out-Null }
New-Item -ItemType Junction -Path $Link -Target $Target | Out-Null
Write-Host "Junction created: $Link -> $Target"
