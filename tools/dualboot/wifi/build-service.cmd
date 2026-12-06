@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64_arm64 >nul
if errorlevel 1 exit /b %errorlevel%
cd /d "%~dp0"
cl /nologo /W4 /WX /O2 /MT /D_CRT_SECURE_NO_WARNINGS /Fe:"%~dp0install-service.exe" install-service.c /link /MACHINE:ARM64 /SUBSYSTEM:CONSOLE Advapi32.lib
exit /b %errorlevel%
