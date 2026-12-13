param([ValidatePattern('^(publish|build-[\w-]+)$')][string]$Output = 'publish')
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install Visual Studio Build Tools with Desktop development with C++.' }
    New-Item obj,$Output -ItemType Directory -Force | Out-Null
    $envCmd = "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul"
    $cl = 'cl /nologo /std:c++20 /utf-8 /EHsc /W4 /O2 /MT /DUNICODE /D_UNICODE'
    & cmd.exe /d /c "$envCmd && rc /nologo /fo obj\Flags.res Flags.rc && rc /nologo /fo obj\Dialog.res Dialog.rc"
    if ($LASTEXITCODE) { throw 'Resource build failed' }
    & cmd.exe /d /c "$envCmd && $cl /LD /Fo:obj\Clock.obj Clock.cpp obj\Flags.res /link /out:$Output\DualClock.Xaml.dll /implib:obj\Clock.lib windowsapp.lib ole32.lib user32.lib"
    if ($LASTEXITCODE) { throw 'DLL build failed' }
    & cmd.exe /d /c "$envCmd && $cl /Fo:obj\Host.obj Host.cpp obj\Dialog.res /link /subsystem:windows /out:$Output\DualClock.exe user32.lib advapi32.lib windowsapp.lib ole32.lib shell32.lib uuid.lib comctl32.lib gdi32.lib"
    if ($LASTEXITCODE) { throw 'Host build failed' }
} finally { Pop-Location }
