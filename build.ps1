param(
    [Parameter(Mandatory)][string]$Sdk,
    [string]$Out = (Join-Path $PSScriptRoot 'build')
)
$ErrorActionPreference = 'Stop'
$sdkRoot = (Resolve-Path -LiteralPath $Sdk).Path
$source = Join-Path $PSScriptRoot 'src'
$build = [IO.Directory]::CreateDirectory($Out).FullName
$objects = [IO.Directory]::CreateDirectory((Join-Path $build 'obj')).FullName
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
