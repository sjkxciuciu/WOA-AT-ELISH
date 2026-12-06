@echo off
rem W3: configure Mesa (turnip only) for Windows ARM64 with llvm-mingw.  Usage: configure-mingw.cmd [extra meson args]
setlocal
set HERE=%~dp0
set PATH=%HERE%venv\Scripts;%HERE%winflexbison;%HERE%glslang\bin;%HERE%llvm-mingw\llvm-mingw-20261104-ucrt-x86_64\bin;%PATH%
cd /d %HERE%src\mesa-26.2.7
meson setup %HERE%build-mingw --cross-file %HERE%arm64-mingw.ini --wipe ^
  -Dbuildtype=debugoptimized ^
  -Dplatforms=windows -Dvulkan-drivers=freedreno -Dgallium-drivers= ^
  -Dfreedreno-kmds=wddm -Dllvm=disabled -Dopengl=false -Degl=disabled ^
  -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled ^
  -Dvideo-codecs= -Dshader-cache=disabled -Dzstd=disabled -Dexpat=disabled ^
  -Dbuild-tests=false -Dvalgrind=disabled -Dlibunwind=disabled ^
  -Dmicrosoft-clc=disabled -Dspirv-to-dxil=false %*
