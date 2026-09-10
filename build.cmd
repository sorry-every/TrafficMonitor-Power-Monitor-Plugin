@echo off
setlocal
if not exist build mkdir build
if not exist plugins mkdir plugins
cl /nologo /LD /clr /EHa /O2 /MD /W3 /DWIN32 /D_WINDOWS PurePowerPlugin.cpp /Fo:build\ /link /OUT:plugins\PurePower.dll
exit /b %errorlevel%
