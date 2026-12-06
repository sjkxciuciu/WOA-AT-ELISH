@echo off
rem D2 host test bed (2026-11-18): x64 build of the D3D UMD (same sources and options as
rem configure-umd.cmd) for running sysd3d11test --sw on this PC.  Output:
rem build-umd-x64\src\gallium\targets\d3d10umd\elishumd.dll
setlocal
set HERE=%~dp0
set PATH=%HERE%venv\Scripts;%HERE%winflexbison;%HERE%glslang\bin;%HERE%llvm-mingw\llvm-mingw-20261104-ucrt-x86_64\bin;%PATH%
cd /d %HERE%src\mesa-26.2.7
meson setup %HERE%build-umd-x64-rel --cross-file %HERE%x64-mingw.ini  ^
  -Dbuildtype=debugoptimized -Db_ndebug=true ^
  -Dplatforms=windows -Dvulkan-drivers= -Dgallium-drivers=softpipe,zink ^
  -Dgallium-d3d10umd=true -Dgallium-d3d10-dll-name=elishumd ^
  -Dllvm=disabled -Dopengl=false -Degl=disabled ^
  -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled ^
  -Dvideo-codecs= -Dshader-cache=disabled -Dzstd=disabled -Dexpat=disabled ^
  -Dbuild-tests=false -Dvalgrind=disabled -Dlibunwind=disabled ^
  -Dmicrosoft-clc=disabled -Dspirv-to-dxil=false %*

