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

cmake --preset windows-x64 || goto fail
for %%c in (Release Debug) do (
    cmake --build build/Helix --config %%c --parallel 4 || goto fail
    cmake --install build/Helix --config %%c --prefix "%SDK%" || goto fail
)

cmake -S GameServer -B build/GameServer -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=%SDK%;%DEPS%" || goto fail
echo Open build\Helix\Helix.slnf or build\GameServer\GameServer.slnf in Visual Studio.
popd
exit /b 0

:fail
popd
exit /b 1
