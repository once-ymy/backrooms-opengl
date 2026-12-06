# build.ps1 —— 用 VS2022 的 cl.exe 编译（无需打开 IDE）
# 说明：批处理里只出现相对路径与纯 ASCII 路径，避免中文/日文路径在 cmd 代码页下丢字
$ErrorActionPreference = "Stop"

$vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
$ogl    = "C:\Users\once\OneDrive\Desktop\tushanji\OpenGL"
$glm    = "C:\Users\once\OneDrive\Desktop\tushanji\glm"

Set-Location -Path (Split-Path -Parent $MyInvocation.MyCommand.Path)
New-Item -ItemType Directory -Force -Path "build" | Out-Null

$cmd = @"
@echo off
call "$vcvars" >nul
cl /nologo /std:c++17 /utf-8 /EHsc /MDd /FS /Zi /O2 /W3 ^
 /I include /I "$ogl\include" /I "$glm" ^
 src\main.cpp src\glad.c ^
 /Fo:build\ /Fd:build\vc143.pdb ^
 /Fe:build\Backrooms.exe ^
 /link /LIBPATH:"$ogl\libs" glfw3.lib opengl32.lib gdi32.lib user32.lib shell32.lib
"@

Set-Content -Path "build\_build.cmd" -Value $cmd -Encoding ASCII
cmd /c "build\_build.cmd"
$code = $LASTEXITCODE
if ($code -ne 0) { Write-Host "构建失败，退出码 $code" -ForegroundColor Red; exit $code }
Write-Host "构建成功: build\Backrooms.exe" -ForegroundColor Green
