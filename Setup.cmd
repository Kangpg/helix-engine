@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "SDK=%CD%\build\CoreSDK"
set "DEPS=%CD%\build\helix-deps"

cmake --preset windows-x64 || goto fail
for %%c in (Release Debug) do (
    cmake --build build/Helix --config %%c --parallel 4 || goto fail
    cmake --install build/Helix --config %%c --prefix "%SDK%" || goto fail
)
echo Engine: build\Helix\Helix.slnf
if /i "%~1"=="core" goto done
cmake -S GameServer -B build/GameServer -G "Visual Studio 17 2022" -A x64 "-Dhelix_DIR=%SDK%\lib\cmake\helix" "-DCMAKE_PREFIX_PATH=%SDK%" || goto fail
echo Sample: build\GameServer\GameServer.slnf

cmake -S cmake/dependencies -B build/deps-x64 -G "Visual Studio 17 2022" -A x64 "-DCMAKE_INSTALL_PREFIX=%DEPS%" || goto fail
for %%c in (Release Debug) do (
    cmake --build build/deps-x64 --config %%c --target INSTALL --parallel 4 || goto fail
)
cmake -S Tests -B build/Tests -G "Visual Studio 17 2022" -A x64 "-Dhelix_DIR=%SDK%\lib\cmake\helix" "-DCMAKE_PREFIX_PATH=%SDK%;%DEPS%" || goto fail
echo Tests: Tests\HelixTests.slnf

:done
popd
exit /b 0
:fail
popd
exit /b 1
