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

REM Auto-detect CMake generator (prefer Ninja, fallback to NMake Makefiles)
set "CMAKE_GEN=NMake Makefiles"
where ninja >nul 2>&1
if not errorlevel 1 set "CMAKE_GEN=Ninja"

if not exist "build\mimalloc_static.obj" (
    echo [0.1/3] Compiling Microsoft mimalloc v2.1.9 static amalgamation ...
    cl /nologo /TP /std:c++17 /O2 /Ob2 /Oi /Ot /MT /W0 /DNDEBUG /c ^
        /DMI_DEBUG=0 /DMI_WIN_USE_FLS=1 /DMI_SKIP_COLLECT_ON_EXIT=1 ^
        /I"third_party\mimalloc\include" ^
        "third_party\mimalloc\src\static.c" ^
        /Fo:"build\mimalloc_static.obj"
    if errorlevel 1 (popd & exit /b 1)
)

if not exist "build\zlib-ng\zlibstatic-ng.lib" (
    echo [0.2/3] Building zlib-ng v2.2.4 static library ^(Generator: %CMAKE_GEN%, /MT^) ...
    cmake -S "third_party\zlib-ng" -B "build\zlib-ng" -G "%CMAKE_GEN%" ^
        -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DZLIB_COMPAT=OFF ^
        -DZLIB_ENABLE_TESTS=OFF -DWITH_GTEST=OFF -DWITH_BENCHMARKS=OFF ^
        -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
    if errorlevel 1 (popd & exit /b 1)
    cmake --build "build\zlib-ng"
    if errorlevel 1 (popd & exit /b 1)
)

if not exist "build\libdeflate\deflatestatic.lib" (
    echo [0.3/3] Building libdeflate v1.23 static library ^(Generator: %CMAKE_GEN%, /MT^) ...
    cmake -S "third_party\libdeflate" -B "build\libdeflate" -G "%CMAKE_GEN%" ^
        -DCMAKE_BUILD_TYPE=Release -DLIBDEFLATE_BUILD_SHARED_LIB=OFF ^
        -DLIBDEFLATE_BUILD_GZIP=OFF -DLIBDEFLATE_BUILD_TESTS=OFF ^
        -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
    if errorlevel 1 (popd & exit /b 1)
    cmake --build "build\libdeflate"
    if errorlevel 1 (popd & exit /b 1)
)

set "INC_FLAGS=/I. /Icore /Inative /Iscript /Idiag /Ithird_party\mimalloc\include /Ibuild\zlib-ng /Ithird_party\libdeflate"

echo [0.5/3] Compiling runtime-dispatched AVX2 SIMD kernels ^(/arch:AVX2, guarded by core\cpu_features.cpp^) ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /arch:AVX2 /fp:precise /c ^
    %INC_FLAGS% ^
    "native\parser_simd_avx2.cpp" ^
    /Fo:"build\parser_simd_avx2.obj"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /arch:AVX2 /fp:precise /c ^
    %INC_FLAGS% ^
    "script\var_simd_avx2.cpp" ^
    /Fo:"build\var_simd_avx2.obj"
if errorlevel 1 (popd & exit /b 1)

echo [1/3] Compiling eu4_perf_accel.dll ^(v3.0.0, baseline x86-64^) ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /fp:precise /LD ^
    %INC_FLAGS% ^
    "dll_main.cpp" ^
    "core\cpu_features.cpp" ^
    "core\async_log.cpp" ^
    "core\compat_shield.cpp" ^
    "core\sig_engine.cpp" ^
    "core\eu4_ctfi.cpp" ^
    "core\eu4_sigs.cpp" ^
    "core\os_tune.cpp" ^
    "core\mod_detect.cpp" ^
    "core\hook_util.cpp" ^
    "core\slab_alloc.cpp" ^
    "native\rk_accel.cpp" ^
    "native\parser_accel.cpp" ^
    "native\zip_accel.cpp" ^
    "native\frame_governor.cpp" ^
    "native\thread_pool_accel.cpp" ^
    "native\sim_cache.cpp" ^
    "native\calcmod_accel.cpp" ^
    "native\render_accel.cpp" ^
    "script\jit_x64.cpp" ^
    "script\var_accel.cpp" ^
    "script\mt_custom.cpp" ^
    "diag\profiler.cpp" ^
    "diag\deep_xray.cpp" ^
    "diag\startup_xray.cpp" ^
    "diag\deep_probes.cpp" ^
    "build\parser_simd_avx2.obj" ^
    "build\var_simd_avx2.obj" ^
    "build\mimalloc_static.obj" ^
    "build\zlib-ng\zlibstatic-ng.lib" ^
    "build\libdeflate\deflatestatic.lib" ^
    /Fe:"build\eu4_perf_accel.dll" ^
    /Fo:"build\\" ^
    /link /DLL /NOIMPLIB /NOEXP advapi32.lib psapi.lib user32.lib
if errorlevel 1 (popd & exit /b 1)

echo [2/3] Compiling test_offline.exe ...
cl /nologo /O2 /W4 /wd4324 /utf-8 /MT /EHsc /std:c++20 /fp:precise ^
    %INC_FLAGS% ^
    "tests\test_offline.cpp" ^
    "core\cpu_features.cpp" ^
    "core\async_log.cpp" ^
    "core\compat_shield.cpp" ^
    "core\sig_engine.cpp" ^
    "core\eu4_ctfi.cpp" ^
    "core\eu4_sigs.cpp" ^
    "core\os_tune.cpp" ^
    "core\mod_detect.cpp" ^
    "core\hook_util.cpp" ^
    "core\slab_alloc.cpp" ^
    "native\parser_accel.cpp" ^
    "native\zip_accel.cpp" ^
    "native\sim_cache.cpp" ^
    "script\jit_x64.cpp" ^
    "build\parser_simd_avx2.obj" ^
    "build\var_simd_avx2.obj" ^
    "build\mimalloc_static.obj" ^
    "build\zlib-ng\zlibstatic-ng.lib" ^
    "build\libdeflate\deflatestatic.lib" ^
    /Fe:"build\test_offline.exe" ^
    /Fo:"build\\" ^
    /link advapi32.lib psapi.lib user32.lib
if errorlevel 1 (popd & exit /b 1)

echo [3/3] Compiling version.dll ^(open-source plugin loader^) ...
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
echo [DONE] Built build\eu4_perf_accel.dll ^(v3.0.0^), build\version.dll, and build\test_offline.exe
endlocal
