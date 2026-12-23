@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio 9.0\Common7\Tools\vsvars32.bat"
if errorlevel 1 exit /b 1
pushd "%~dp0..\.." || exit /b 1
if not exist tests\results\Triton\Base64 mkdir tests\results\Triton\Base64
call :run Debug /MDd /D_DEBUG
if not errorlevel 1 call :run Release /MD /DNDEBUG
set "result=%errorlevel%"
popd
exit /b %result%

:run
set "out=tests\results\Triton\Base64\%1"
cl /nologo %2 %3 /W4 /EHs-c- /DUNICODE /D_UNICODE /Ishared /Fo"%out%.obj" /Fe"%out%.exe" ^
	tests\Triton\Base64.cpp Triton\%1\StreamCoding.obj Triton\%1\Formatting.obj ^
	Triton\%1\CoreDefs.obj Triton\%1\Assert.obj Triton\%1\BaseStream.obj ^
	uuid.lib ole32.lib oleaut32.lib user32.lib
if errorlevel 1 exit /b 1
"%out%.exe"
exit /b %errorlevel%
