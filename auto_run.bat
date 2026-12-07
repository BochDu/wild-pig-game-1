@echo off
setlocal
set "ROOT=%~dp0."
set "BUILD=%~dp0build\game"
cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%BUILD%" --config Release --target pig || exit /b 1
if exist "%BUILD%\Release\pig.exe" (
    "%BUILD%\Release\pig.exe"
) else (
    "%BUILD%\pig.exe"
)
