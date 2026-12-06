@echo off
rem W3: build the llvm-mingw Mesa tree.  Usage: build-mingw.cmd [ninja args]
setlocal
set HERE=%~dp0
set PATH=%HERE%venv\Scripts;%HERE%winflexbison;%HERE%glslang\bin;%HERE%llvm-mingw\llvm-mingw-20261104-ucrt-x86_64\bin;%PATH%
ninja -C %HERE%build-mingw %*
