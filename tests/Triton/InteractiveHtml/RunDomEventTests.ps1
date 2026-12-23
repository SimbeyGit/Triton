param([string] $ResultsPath = 'tests/results/Triton/InteractiveHtml/Phase2/Events')

$ErrorActionPreference = 'Stop'
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$core = Join-Path $repo 'shared/library/core'
$triton = Join-Path $repo 'Triton'
foreach($configuration in 'Debug', 'Release')
{
	$output = Join-Path (Join-Path $repo $ResultsPath) $configuration
	New-Item -ItemType Directory -Force -Path $output | Out-Null
	$build = Join-Path $output 'Build.cmd'
	$flags = if($configuration -eq 'Debug') { '/MTd /D_DEBUG /Od' } else { '/MT /O2 /DNDEBUG' }
	$paths = @("$PSScriptRoot\DomEventTests.cpp", "$triton\TritonDomEvents.cpp",
		"$core\BaseUnknown.cpp", "$core\CoreDefs.cpp", "$core\Assert.cpp")
	$sources = ($paths | ForEach-Object { '"' + $_ + '"' }) -join ' '
	[IO.File]::WriteAllLines($build, @(
		'@echo off',
		'call "C:\Program Files (x86)\Microsoft Visual Studio 9.0\Common7\Tools\vsvars32.bat"',
		'if errorlevel 1 exit /b %errorlevel%',
		('cl /nologo /W4 /EHs-c- /DUNICODE /D_UNICODE ' + $flags + ' /I"' + $repo + '" /I"' +
			$repo + '\shared" /Fo"' + $output.Replace('\', '/') + '/" /Fe"' + $output +
			'\DomEventTests.exe" ' + $sources + ' ole32.lib oleaut32.lib uuid.lib user32.lib'),
		'exit /b %errorlevel%'
	), [Text.Encoding]::ASCII)
	& $env:ComSpec /d /c $build | Tee-Object -FilePath (Join-Path $output 'Build.log')
	if($LASTEXITCODE) { throw "Event test build failed in $configuration." }
	& (Join-Path $output 'DomEventTests.exe') | Tee-Object -FilePath (Join-Path $output 'Test.log')
	if($LASTEXITCODE) { throw "Event tests failed in $configuration." }
}
