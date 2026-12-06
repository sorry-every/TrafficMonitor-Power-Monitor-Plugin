@echo off
setlocal
if not exist build mkdir build
if not exist plugins mkdir plugins
cl /nologo /c /std:c++17 /EHsc /utf-8 /O2 /MD /W3 /DWIN32 /D_WINDOWS EnergyHistory.cpp EnergyWindow.cpp /Fo:build\
if errorlevel 1 exit /b %errorlevel%
cl /nologo /LD /clr /EHa /utf-8 /O2 /MD /W3 /DWIN32 /D_WINDOWS PurePowerPlugin.cpp build\EnergyHistory.obj build\EnergyWindow.obj /Fo:build\ /link /OUT:plugins\PurePower.dll Comctl32.lib User32.lib Gdi32.lib
exit /b %errorlevel%
