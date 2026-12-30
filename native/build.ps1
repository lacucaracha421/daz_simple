param([switch]$Direct)
$ErrorActionPreference = "Stop"
$base = Split-Path $PSScriptRoot -Parent
$sdk = Join-Path $base 'sdk\Content\Daz Studio 6.26+ BETA SDK Latest'
$qt = Join-Path $base 'sdk\qt'
$vs = & 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe' -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC Build Tools are required' }
$unit = if ($Direct) { "direct" } else { "plugin" }
$dll = if ($Direct) { "dsp_direct_pose.dll" } else { "dsp_tasha_pose.dll" }
$source = "$PSScriptRoot\$unit.cpp"
Push-Location -LiteralPath "$base\build"
$savedPath = $env:Path
try {
    $env:Path = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer;'+$savedPath
    $includes = @("$sdk\include","$qt\include","$qt\mkspecs\win32-msvc")
    $includes += @('QtCore','QtGui','QtWidgets','QtXml','QtNetwork','QtOpenGL','QtOpenGLWidgets','QtPrintSupport','QtConcurrent') | ForEach-Object { "$qt\include\$_" }
    $inc = ($includes | ForEach-Object { '/I"'+$_+'"' }) -join ' '
    $flags = '/nologo /LD /std:c++17 /Zc:__cplusplus /permissive- /utf-8 /MD /EHsc /O2 /DNDEBUG /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32 /D_WINDOWS /DQT_NO_DEBUG /DDZ_QT_MIGRATION /D_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR'
    $libs = 'dzcore.lib dzsdkmemory.lib Qt6Core.lib Qt6Widgets.lib Qt6Gui.lib Qt6Xml.lib'
    & $env:ComSpec /d /c "call ""$vs\Common7\Tools\VsDevCmd.bat"" -no_logo -arch=x64 -host_arch=x64 && cl $flags $inc ""$source"" ""$sdk\include\dzsdkmemorydefines.cpp"" /Fe:$dll /link /DEF:""$PSScriptRoot\$unit.def"" /LIBPATH:""$sdk\x64\lib"" /LIBPATH:""$qt\lib"" $libs"
    if ($LASTEXITCODE) { throw 'DAZ plugin build failed' }
} finally {
    $env:Path = $savedPath
    Pop-Location
}
