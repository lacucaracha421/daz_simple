param([string]$OutputName="TashaPose")
$ErrorActionPreference='Stop'
if($OutputName -notmatch '^[A-Za-z0-9_-]+$'){throw 'Invalid output name'}
$vs=& 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe' -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$vs){throw "MSVC Build Tools are required"}
Push-Location -LiteralPath $PSScriptRoot
try {
    $savedPath=$env:Path
    $env:Path='C:\Program Files (x86)\Microsoft Visual Studio\Installer;'+$savedPath
    if(!(Test-Path -LiteralPath '.\build')){New-Item -ItemType Directory -Path '.\build' | Out-Null}
    & "$PSScriptRoot\layout.ps1"
    & $env:ComSpec /d /c "call ""$vs\Common7\Tools\VsDevCmd.bat"" -no_logo -arch=x64 -host_arch=x64 && cl /nologo /utf-8 /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /DNOMINMAX /W3 /Fo:build\TashaPose.obj /Fe:$OutputName.exe TashaPose.cpp /link /SUBSYSTEM:WINDOWS"
    if($LASTEXITCODE){throw "Compilation failed"}
} finally {$env:Path=$savedPath; Pop-Location}
