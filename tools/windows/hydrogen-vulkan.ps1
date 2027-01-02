# Puts Mesa's OpenGL (with Zink, OpenGL on Vulkan) next to javaw.exe, or removes it.
#   Enable:  .\hydrogen-vulkan.ps1 -JavaBin "C:\...\bin" -MesaDir "C:\...\mesa\x64"
#   Remove:  .\hydrogen-vulkan.ps1 -JavaBin "C:\...\bin" -Undo
param(
    [Parameter(Mandatory = $true)][string]$JavaBin,
    [string]$MesaDir,
    [switch]$Undo
)
$ErrorActionPreference = 'Stop'
$list = Join-Path $JavaBin 'hydrogen-mesa-files.txt'

if ($Undo) {
    if (-not (Test-Path -LiteralPath $list)) { Write-Host 'Nothing to remove.'; exit 0 }
    foreach ($name in Get-Content -LiteralPath $list) {
        $file = Join-Path $JavaBin $name
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file }
    }
    Remove-Item -LiteralPath $list
    Write-Host 'Removed. The game uses the normal OpenGL driver again.'
    exit 0
}

if (-not (Test-Path -LiteralPath (Join-Path $JavaBin 'javaw.exe'))) { throw "javaw.exe is not in $JavaBin" }
if (-not (Test-Path -LiteralPath "$env:SystemRoot\System32\vulkan-1.dll")) {
    throw 'Vulkan was not found on this PC. Nothing was changed.'
}
if (-not $MesaDir) { throw 'Give -MesaDir (the x64 folder of the extracted mesa-dist-win release).' }

$required = 'opengl32.dll', 'libgallium_wgl.dll'
foreach ($name in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $MesaDir $name))) { throw "$name is not in $MesaDir" }
}
$files = $required + @('libglapi.dll' | Where-Object { Test-Path -LiteralPath (Join-Path $MesaDir $_) })
if (-not (Test-Path -LiteralPath $list)) {
    foreach ($name in $files) {
        if (Test-Path -LiteralPath (Join-Path $JavaBin $name)) {
            throw "$name already exists in $JavaBin and was not put there by this script."
        }
    }
}
$files | Set-Content -LiteralPath $list
foreach ($name in $files) { Copy-Item -LiteralPath (Join-Path $MesaDir $name) -Destination $JavaBin -Force }
Write-Host 'Done. Start the game with the environment variable GALLIUM_DRIVER=zink.'
