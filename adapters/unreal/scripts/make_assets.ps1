# Creates / updates all meshes and materials of the plugin by running the PSMakeAssets commandlet
# (Plugins/ParametricScenes/Source/ParametricScenesEditor/Private/Commandlets/PSMakeAssetsCommandlet.cpp).
# The assets land in <plugin>/Content/Meshes and Content/Materials (the plugin folder is a junction into this repo).
# -ForceLevel recreates the level L_WellSanctuary (by default an existing level is kept, so manual edits survive).
# Meshes / materials are regenerated only when the generator sources changed (stamp Content/ps_assets.stamp): -ForceAssets regenerates always,
# -WriteStamp only records the current signature (after an edit that does not change the assets).
# Manually changeable: -Project (path of the .uproject) and -EditorCmd (UnrealEditor-Cmd.exe of the engine).
# Rules:
#   - The project's editor must be CLOSED (the commandlet writes the same files). If it is open the script says so,
#     closes nothing and exits 1.
#   - The plugin C++ must be built (Build.bat ParametricSceneEditor Win64 Development) after any change in the commandlet.
# Exit code = exit code of the commandlet (0 = ok, 1 = errors in the log).
param(
	[string]$Project = "D:\Unreal Projects\Parametric\ParametricScene\ParametricScene.uproject",
	[string]$EditorCmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe",
	[switch]$ForceLevel,
	[switch]$ForceAssets,
	[switch]$WriteStamp
)

if (-not (Test-Path -LiteralPath $Project -PathType Leaf)) { Write-Error "Project not found: $Project"; exit 1 }
if (-not (Test-Path -LiteralPath $EditorCmd -PathType Leaf)) { Write-Error "UnrealEditor-Cmd.exe not found: $EditorCmd"; exit 1 }

# An open editor of this project shows a window titled "<ProjectName> - Unreal Editor".
$Name = [System.IO.Path]::GetFileNameWithoutExtension($Project)
$Open = Get-Process -Name "UnrealEditor" -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowTitle -like "$Name*" }
if ($Open) {
	Write-Host "The editor of '$Name' is open (window: '$($Open[0].MainWindowTitle)'). Close it (save assets first) and run this script again. Nothing was closed."
	exit 1
}

# Log of the run: <plugin>/Saved/Logs/PSMakeAssets.log (UE -abslog; the folder is git-ignored). Manually changeable: $Log.
$LogDir = Join-Path $PSScriptRoot "..\Plugins\ParametricScenes\Saved\Logs"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Log = Join-Path (Resolve-Path $LogDir).Path "PSMakeAssets.log"
if (Test-Path -LiteralPath $Log) { Remove-Item -LiteralPath $Log -Force }

$ExtraArgs = @(); if ($ForceLevel) { $ExtraArgs += "-ForceLevel" }; if ($ForceAssets) { $ExtraArgs += "-ForceAssets" }; if ($WriteStamp) { $ExtraArgs += "-WriteStamp" }
& $EditorCmd $Project -run=PSMakeAssets -unattended -nopause -nosplash "-abslog=$Log" @ExtraArgs | Out-Host
$EngineCode = $LASTEXITCODE

# The engine exit code is 1 whenever ANY error is logged (e.g. project-level GameFeatureData errors that are not ours). The verdict
# of the commandlet is its own final line "PSMakeAssets: done, errors = N" in the log file; a missing line (crash) counts as failure.
$Done = $null
if (Test-Path -LiteralPath $Log) { $Done = Select-String -LiteralPath $Log -Pattern "PSMakeAssets: done, errors = (\d+)" | Select-Object -Last 1 }
if ($Done) {
	$Code = [int]$Done.Matches[0].Groups[1].Value
	Write-Host $Done.Line
} else {
	$Code = 1
	Write-Host "PSMakeAssets: no 'done' line in the log (crash or the commandlet did not start). Engine exit code: $EngineCode"
}
Write-Host "Log: $Log"
Write-Host "PSMakeAssets exit code: $Code"
exit $Code
