@echo off
setlocal

REM Auto-detect MSVC x64 toolchain if cl.exe is not already in PATH
where cl >nul 2>&1
if not errorlevel 1 goto :have_cl

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_cl

set "VS_PATH="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_PATH=%%i"
if not defined VS_PATH goto :no_cl
if not exist "%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat" goto :no_cl

call "%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>&1
if not errorlevel 1 goto :have_cl

:no_cl
echo [ERROR] MSVC x64 compiler ^(cl.exe^) not found. Run from "x64 Native Tools Command Prompt for VS" or install Visual Studio C++ Build Tools.
exit /b 1

:have_cl
pushd "%~dp0"
if not exist "build" mkdir "build"

if not exist "build\mimalloc_static.obj" (
    echo [0/3] Compiling Microsoft mimalloc v2.1.9 static amalgamation ...
    cl /nologo /TP /std:c++17 /O2 /Ob2 /Oi /Ot /MT /W0 /DNDEBUG /c ^
        /DMI_DEBUG=0 /DMI_WIN_USE_FLS=1 /DMI_SKIP_COLLECT_ON_EXIT=1 ^
        /I"third_party\mimalloc\include" ^
        "third_party\mimalloc\src\static.c" ^
        /Fo:"build\mimalloc_static.obj"
    if errorlevel 1 (popd & exit /b 1)
)

echo [0.5/3] Compiling runtime-dispatched AVX2 SIMD parser kernels (/arch:AVX2) ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /arch:AVX2 /fp:precise /c ^
    /I"." ^
    "parser_simd_avx2.cpp" ^
    /Fo:"build\parser_simd_avx2.obj"
if errorlevel 1 (popd & exit /b 1)

echo [1/3] Compiling eu4_perf_accel.dll (v2.0.0-dev) ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /fp:precise /LD ^
    /I"." ^
    /I"third_party\mimalloc\include" ^
    "dll_main.cpp" ^
    "async_log.cpp" ^
    "compat_shield.cpp" ^
    "os_tune.cpp" ^
    "mod_detect.cpp" ^
    "hook_util.cpp" ^
    "jit_x64.cpp" ^
    "slab_alloc.cpp" ^
    "profiler.cpp" ^
    "deep_xray.cpp" ^
    "startup_xray.cpp" ^
    "rk_accel.cpp" ^
    "parser_accel.cpp" ^
    "var_accel.cpp" ^
    "mt_custom.cpp" ^
    "build\parser_simd_avx2.obj" ^
    "build\mimalloc_static.obj" ^
    /Fe:"build\eu4_perf_accel.dll" ^
    /Fo:"build\\" ^
    /link /DLL /NOIMPLIB /NOEXP advapi32.lib psapi.lib shell32.lib
if errorlevel 1 (popd & exit /b 1)

echo [2/3] Compiling test_offline.exe ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /fp:precise ^
    /I"." ^
    /I"third_party\mimalloc\include" ^
    "test_offline.cpp" ^
    "async_log.cpp" ^
    "compat_shield.cpp" ^
    "os_tune.cpp" ^
    "parser_accel.cpp" ^
    "mod_detect.cpp" ^
    "hook_util.cpp" ^
    "jit_x64.cpp" ^
    "slab_alloc.cpp" ^
    "build\parser_simd_avx2.obj" ^
    "build\mimalloc_static.obj" ^
    /Fe:"build\test_offline.exe" ^
    /Fo:"build\\" ^
    /link advapi32.lib psapi.lib shell32.lib
if errorlevel 1 (popd & exit /b 1)

echo [3/3] Compiling version.dll (open-source plugin loader) ...
ml64 /nologo /c /Fo"build\version_thunks.obj" "loader\version_thunks.asm"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /O2 /W4 /utf-8 /MT /LD ^
    "loader\version_proxy.cpp" ^
    "build\version_thunks.obj" ^
    /Fe:"build\version.dll" ^
    /Fo:"build\\" ^
    /link /DLL /NOIMPLIB /NOEXP /DEF:"loader\version_proxy.def" kernel32.lib
if errorlevel 1 (popd & exit /b 1)

popd
echo [DONE] Built build\eu4_perf_accel.dll, build\version.dll, and build\test_offline.exe
endlocal
