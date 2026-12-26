param([switch] $DocumentLoading, [string] $ResultsPath, [switch] $ScriptInterop)

$ErrorActionPreference = 'Stop'
$tritonRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
if(!$ResultsPath)
{
	$ResultsPath = if($DocumentLoading) { 'tests/results/Triton/Milestone2' } else { 'tests/results/Triton/Milestone1' }
}
$tritonResults = Join-Path $tritonRoot $ResultsPath
$tritonCore = Join-Path $tritonRoot 'shared/library/core'
New-Item -ItemType Directory -Force -Path $tritonResults | Out-Null
$tritonBuild = Join-Path $tritonResults 'Build.cmd'
$tritonCommands = @(
	'@echo off',
	'call "C:\Program Files (x86)\Microsoft Visual Studio 9.0\Common7\Tools\vsvars32.bat"',
	'if errorlevel 1 exit /b %errorlevel%',
	('cl.exe /nologo /MT /W4 /EHs-c- /DUNICODE /D_UNICODE /I"' + $tritonRoot +
		'" /Fo"' + ($tritonResults.Replace('\','/')) + '/" /Fe"' + $tritonResults + '\ShellTests.exe" "' +
		$PSScriptRoot + '\ShellTests.cpp" "' + $PSScriptRoot + '\..\Milestone2\DocumentTests.cpp" "' +
		$tritonCore + '\BaseUnknown.cpp" "' + $tritonCore + '\CoreDefs.cpp" "' + $tritonCore +
		'\Assert.cpp" ole32.lib oleaut32.lib oleacc.lib uuid.lib user32.lib gdi32.lib shlwapi.lib'),
	'exit /b %errorlevel%'
)
[IO.File]::WriteAllLines($tritonBuild, $tritonCommands, [Text.Encoding]::ASCII)
& $env:ComSpec /d /c $tritonBuild 2>&1 | Tee-Object -FilePath (Join-Path $tritonResults 'build.log')
if($LASTEXITCODE -ne 0)
{
	throw 'Triton OLE shell test compilation failed.'
}
foreach($configuration in 'Debug', 'Release')
{
	$dll = (Resolve-Path -LiteralPath (Join-Path $tritonRoot "target/$configuration/Triton.dll")).Path
	$arguments = @($dll)
	if($DocumentLoading)
	{
		$arguments += Join-Path $tritonResults "$configuration-local.html"
	}
	& (Join-Path $tritonResults 'ShellTests.exe') @arguments | Tee-Object -FilePath (Join-Path $tritonResults "$configuration.log")
	if($LASTEXITCODE -ne 0)
	{
		throw "Triton OLE shell tests failed for $configuration."
	}
	if($ScriptInterop)
	{
		& (Join-Path $tritonResults 'ShellTests.exe') $dll --script-interop |
			Tee-Object -FilePath (Join-Path $tritonResults "$configuration-interop.log")
		if($LASTEXITCODE -ne 0)
		{
			throw "Triton native and script interoperability tests failed for $configuration."
		}
	}
}
