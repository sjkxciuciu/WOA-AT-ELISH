@echo off
rem D1b-4f (2026-11-22): release copy of configure-umd.cmd - asserts off (b_ndebug=true), build-umd2-rel. Original header:: configure the D3D10 UMD build (gallium d3d10umd frontend + zink -> Vulkan
rem loader -> turnip, softpipe as the fallback the frontend's meson insists on), separate from the
rem turnip build in build-mingw.  (build-umd2: build-umd has a stale thin libnir.a from before HAVE_GFX_COMPUTE.)  Output: build-umd2\src\gallium\targets\d3d10umd\elishumd.dll.
setlocal
set HERE=%~dp0
set PATH=%HERE%venv\Scripts;%HERE%winflexbison;%HERE%glslang\bin;%HERE%llvm-mingw\llvm-mingw-20261104-ucrt-x86_64\bin;%PATH%
cd /d %HERE%src\mesa-26.2.7
meson setup %HERE%build-umd2-rel --cross-file %HERE%arm64-mingw.ini ^
  -Dbuildtype=debugoptimized -Db_ndebug=true ^
  -Dplatforms=windows -Dvulkan-drivers= -Dgallium-drivers=softpipe,zink ^
  -Dgallium-d3d10umd=true -Dgallium-d3d10-dll-name=elishumd ^
  -Dllvm=disabled -Dopengl=false -Degl=disabled ^
  -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled ^
  -Dvideo-codecs= -Dshader-cache=disabled -Dzstd=disabled -Dexpat=disabled ^
  -Dbuild-tests=false -Dvalgrind=disabled -Dlibunwind=disabled ^
  -Dmicrosoft-clc=disabled -Dspirv-to-dxil=false %*

