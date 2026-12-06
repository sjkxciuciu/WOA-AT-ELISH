@echo off
rem elish G1 (2026-11-29): turnip (WDDM backend) for Windows x64 (games under x64 emulation on ARM64).  Usage: configure-mingw.cmd [extra meson args]
setlocal
set HERE=%~dp0
set PATH=%HERE%venv\Scripts;%HERE%winflexbison;%HERE%glslang\bin;%HERE%llvm-mingw\llvm-mingw-20261104-ucrt-x86_64\bin;%PATH%
cd /d %HERE%src\mesa-26.2.7
meson setup %HERE%build-mingw-x64 --cross-file %HERE%x64-mingw.ini ^
  -Dbuildtype=release ^
  -Dplatforms=windows -Dvulkan-drivers=freedreno -Dgallium-drivers= ^
  -Dfreedreno-kmds=wddm -Dllvm=disabled -Dopengl=false -Degl=disabled ^
  -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled ^
  -Dvideo-codecs= -Dshader-cache=disabled -Dzstd=disabled -Dexpat=disabled ^
  -Dbuild-tests=false -Dvalgrind=disabled -Dlibunwind=disabled ^
  -Dmicrosoft-clc=disabled -Dspirv-to-dxil=false %*
