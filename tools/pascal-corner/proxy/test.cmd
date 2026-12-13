@echo off
setlocal
pushd "%~dp0" || exit /b 1
node extract-test.cjs || goto fail
cl /nologo /std:c++17 /EHsc /Iout /Foout\test.obj /Fe:out\test.exe test.cpp d3d12.lib d3dcompiler.lib || goto fail
out\test.exe || goto fail
popd
exit /b 0
:fail
popd
exit /b 1
