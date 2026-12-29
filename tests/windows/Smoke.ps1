# Run in a signed-in Windows desktop session. No service or administrator rights.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string] $Stage,
    [Parameter(Mandatory=$true)][string] $RunDir,
    [string] $Python = 'python',
    [string] $IoTest,
    [switch] $IoOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($IoOnly -and !$IoTest) { throw '-IoOnly requires -IoTest.' }
$source = (Resolve-Path -LiteralPath $Stage).Path
if (Test-Path -LiteralPath $RunDir) { throw 'RunDir must be a new directory.' }
$target = (New-Item -ItemType Directory -Path $RunDir).FullName
$files = @('Koma.exe','koma-raw.exe','libraw-koma.dll','WebView2Loader.dll','koma.cl',
           'web','recipes','lensdb','Licenses')
if (!$IoOnly) { $files += @('models','onnxruntime.dll','onnxruntime_providers_shared.dll') }
foreach ($entry in $files) {
    Copy-Item -LiteralPath (Join-Path $source $entry) -Destination $target -Recurse
}
$fixtures = Join-Path $target 'fixtures'
& $Python (Join-Path $PSScriptRoot 'fixtures.py') $fixtures
if ($LASTEXITCODE -ne 0) { throw 'Fixture generation failed.' }

function Get-KomaInputSnapshot {
    $rows = foreach ($file in (Get-ChildItem -LiteralPath $fixtures -File -Recurse -Force | Sort-Object FullName)) {
        $file.FullName + ' ' + (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    }
    return $rows -join [Environment]::NewLine
}

$before = Get-KomaInputSnapshot
if ($IoTest) {
    $io = Join-Path $target 'test_windows_io.exe'
    Copy-Item -LiteralPath $IoTest -Destination $io
    & $io $fixtures (Join-Path $target 'IO')
    if ($LASTEXITCODE -ne 0) { throw "Windows IO check failed with code $LASTEXITCODE" }
}
if ($IoOnly) {
    if ((Get-KomaInputSnapshot) -cne $before) { throw 'Fixture files changed during the IO test.' }
    Write-Output 'PASS native Windows IO with unchanged inputs'
    return
}
$cases = @(
    @{ Name='first'; Mode='--self-test'; Dir='TestRun'; Result=0; Proof='PASS desktop integration' }
    @{ Name='reopen'; Mode='--self-test-reopen'; Dir='TestRun'; Result=0; Proof='PASS persisted exposure' }
    @{ Name='interrupt'; Mode='--self-test-interrupt'; Dir='RecoveryTest'; Result=73; Proof='PASS failed commit visible' }
    @{ Name='recover'; Mode='--self-test-recover'; Dir='RecoveryTest'; Result=0; Proof='PASS recovered one durable edit' }
    @{ Name='confirm'; Mode='--self-test-confirm'; Dir='RecoveryTest'; Result=0; Proof='PASS no duplicate replay' }
    @{ Name='tools'; Mode='--self-test-tools'; Dir='ToolsTest'; Result=0; Proof='PASS Lensfun profile' }
)
foreach ($case in $cases) {
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.UseShellExecute = $false
    $info.FileName = Join-Path $target 'Koma.exe'
    $info.Arguments = $case.Mode
    $info.WorkingDirectory = $target
    $app = [Diagnostics.Process]::Start($info)
    try {
        if (!$app.WaitForExit(220000)) { throw "Timeout in $($case.Name), process $($app.Id)" }
        $log = Join-Path (Join-Path $target $case.Dir) ($case.Name + '.log')
        if (!(Test-Path -LiteralPath $log)) {
            throw "Missing $log. Build the test stage with KOMA_WINDOWS_SMOKE=ON."
        }
        $lines = Get-Content -LiteralPath $log -Encoding UTF8
        $lines | Where-Object { $_ -match '^(PASS|FAIL|Mask)' }
        if ($app.ExitCode -ne $case.Result -or !($lines -match $case.Proof) -or ($lines -match '^FAIL')) {
            throw "$($case.Name) failed with code $($app.ExitCode). See $log"
        }
    } finally {
        $app.Dispose()
    }
}
if ((Get-KomaInputSnapshot) -cne $before) { throw 'Fixture files changed during the test.' }
Write-Output "PASS unchanged input files and six desktop workflows in $target"
