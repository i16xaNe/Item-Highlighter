param(
    [Parameter(Mandatory)][string]$Sdk,
    [string]$Out
)
$ErrorActionPreference = 'Stop'
$sdkRoot = (Resolve-Path -LiteralPath $Sdk).Path
$source = Join-Path $PSScriptRoot 'src'
if (!$Out) {
    $metadata = Get-Content -LiteralPath (Join-Path $source 'ItemHighlighter.cpp') -Raw
    if ($metadata -notmatch 'POEFIXER_PLUGIN_INFO\(\s*"ItemHighlighter"\s*,\s*ITEM_HIGHLIGHTER_NAME\s*,\s*"(?<version>\d+\.\d+\.\d+)"') {
        throw 'Cannot determine the plugin version from POEFIXER_PLUGIN_INFO.'
    }
    $buildRoot = Join-Path $PSScriptRoot 'build'
    $Out = Join-Path $buildRoot $Matches.version
} else {
    $buildRoot = $Out
}
$build = [IO.Directory]::CreateDirectory($Out).FullName
$objects = [IO.Directory]::CreateDirectory((Join-Path $buildRoot 'obj')).FullName
& "$source/embed-icon.ps1" -Directory "$source/icons" -Output "$objects/MechanicIcons.inc"
$flags = @('/nologo', '/EHsc', '/std:c++20', '/utf-8', '/O2', '/MD', '/DNDEBUG',
           '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', "/I$sdkRoot", "/I$sdkRoot/imgui", "/I$source")
$flags += "/I$objects"
$sources = @('ItemHighlighter.cpp', 'RuleEditor.cpp', 'RankingEditor.cpp') | ForEach-Object { Join-Path $source $_ }
$imgui = 'imgui', 'imgui_widgets', 'imgui_tables', 'imgui_draw'
$sources += $imgui | ForEach-Object { Join-Path "$sdkRoot/imgui" "$_.cpp" }
$libraries = 'user32.lib', 'imm32.lib', 'gdi32.lib'

Push-Location -LiteralPath $objects
try {
    & cl.exe @flags /MP4 /DPLUGIN_EXPORTS /LD @sources /link "/OUT:$build/ItemHighlighter.dll" /OPT:REF /OPT:ICF /INCREMENTAL:NO @libraries
    if ($LASTEXITCODE) { throw "Plugin build failed ($LASTEXITCODE)" }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'catalog.json') -Destination $build
} finally {
    Pop-Location
}
