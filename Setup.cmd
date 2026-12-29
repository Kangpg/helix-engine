@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "DEPS=%CD%\build\helix-deps"
set "SDK=%CD%\build\SDK"

rem Dependencies have their own solution. Keep both CRT configurations available.
cmake -S cmake/dependencies -B build/deps-x64 -G "Visual Studio 17 2022" -A x64 "-DCMAKE_INSTALL_PREFIX=%DEPS%" || goto fail
for %%c in (Release Debug) do (
    cmake --build build/deps-x64 --config %%c --target INSTALL --parallel 4 || goto fail
)

cmake --preset windows-x64 -DHELIX_BUILD_TASKS=ON -DHELIX_BUILD_PARALLEL_MMO=ON || goto fail
for %%c in (Release Debug) do (
    cmake --build build/Helix --config %%c --parallel 4 || goto fail
    cmake --install build/Helix --config %%c --prefix "%SDK%" || goto fail
)

cmake -S GameServer -B build/GameServer -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=%SDK%;%DEPS%" || goto fail
cmake -S tests -B build/Tests -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=%SDK%;%DEPS%" || goto fail
echo Engine: build\Helix\Helix.slnf
echo Sample: build\GameServer\GameServer.slnf
echo Tests:  tests\HelixTests.slnf
popd
exit /b 0

:fail
popd
exit /b 1
