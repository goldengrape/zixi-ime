@echo off
setlocal
if not "%1"=="x64" if not "%1"=="x86" exit /b 2
if not defined HLIME_VC exit /b 2
if not defined HLIME_ZSTD exit /b 2
call "%HLIME_VC%" %1
if errorlevel 1 exit /b %errorlevel%
set "ROOT=%CD%"
set "WIN=%ROOT%\packaging\windows"
set "ENG=%ROOT%\outputs\hl-ime\src"
set "DEFINES=/DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 /DHL_COMPACT"
set "OPTS=/nologo /MT /O2 /EHsc /std:c++20 /utf-8 %DEFINES%"
if not exist ".build\objs-%1" mkdir ".build\objs-%1"
pushd ".build\objs-%1"
cl /nologo /MT /O2 /c "%HLIME_ZSTD%"
if errorlevel 1 exit /b %errorlevel%
cl %OPTS% /c "%ENG%\engine.cpp" "%ENG%\api.cpp" "%WIN%\tip.cpp" "%WIN%\registration.cpp" "%WIN%\smoke.cpp"
if errorlevel 1 exit /b %errorlevel%
pushd "%WIN%"
rc /nologo /fo "%ROOT%\.build\objs-%1\branding.res" branding.rc
if errorlevel 1 exit /b %errorlevel%
popd
link /nologo /DLL /DYNAMICBASE /NXCOMPAT /DEF:"%WIN%\exports.def" /OUT:HLIME.dll engine.obj api.obj tip.obj registration.obj zstddeclib.obj branding.res ole32.lib oleaut32.lib uuid.lib user32.lib gdi32.lib advapi32.lib
if errorlevel 1 exit /b %errorlevel%
link /nologo /DYNAMICBASE /NXCOMPAT /OUT:HLIMECheck.exe engine.obj api.obj smoke.obj tip.obj zstddeclib.obj ole32.lib oleaut32.lib uuid.lib user32.lib gdi32.lib
if errorlevel 1 exit /b %errorlevel%
popd
exit /b 0
