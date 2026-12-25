# Rebuild XenonRecomp (tools/XenonRecomp) and regenerate recomp/downpour/generated. Prints a summary of
# unsupported instructions and other recompiler errors.
#   powershell tools/recomp.ps1
param(
    [ValidateSet('downpour')][string]$Game = 'downpour',
    [switch]$NoBuild,
    [string]$BuildDir = 'build\xenonrecomp')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$vc   = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$bld  = Join-Path $root $BuildDir
$games = @($Game)
function Get-Xex([string]$g) { return "source\$g\default_unpacked.xex" }

if (-not $NoBuild) {
    $cfg = ''
    if (-not (Test-Path (Join-Path $bld 'CMakeCache.txt'))) {
        $src = Join-Path $root 'tools\XenonRecomp'
        $cfg = "cmake -S `"$src`" -B `"$bld`" -G Ninja -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=RelWithDebInfo && "
    }
    $cmd = "call `"$vc`" >nul && set PATH=C:\Program Files\LLVM\bin;%PATH% && $cfg cmake --build `"$bld`""
    cmd /c $cmd | Select-Object -Last 3
    if ($LASTEXITCODE -ne 0) { throw "XenonRecomp build failed" }
}

foreach ($g in $games) {
    $out = Join-Path $root "recomp\$g\generated"
    $log = Join-Path $root "build\xenonrecomp_$g.log"
    $xex = Get-Xex $g
    if (-not (Test-Path (Join-Path $root $xex))) {
        "[$g] skipped: $xex not found"
        continue
    }
    if (-not (Test-Path (Join-Path $root "tools\$g\config.toml"))) {
        "[$g] skipped: tools\$g\config.toml not written yet"
        continue
    }
    if (Test-Path $out) { Get-ChildItem -LiteralPath $out -File | Remove-Item -Force }
    New-Item -ItemType Directory -Force $out | Out-Null

    Push-Location (Join-Path $root "tools\$g")
    # Windows PowerShell 5.1 writes *> as UTF-16, which the Python report tools cannot read, and
    # under 'Stop' it turns native stderr lines into errors. Pipe through Out-File as ASCII instead
    # (cmd /c quoting breaks on a repo path with spaces).
    $exe = Join-Path $bld 'XenonRecomp\XenonRecomp.exe'
    $ErrorActionPreference = 'Continue'
    & $exe (Join-Path $root "tools\$g\config.toml") (Join-Path $root 'tools\XenonRecomp\XenonUtils\ppc_context.h') 2>&1 |
        ForEach-Object { "$_" } | Out-File -Encoding ascii $log
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    Pop-Location

    $lines = Get-Content $log | Where-Object { $_ -notmatch '^Recompiling functions' }
    $u  = $lines | Select-String 'Unrecognized instruction at \w+: (\S+)' | ForEach-Object { $_.Matches[0].Groups[1].Value }
    $sw = $lines | Select-String 'Switch case at (\w+)' | ForEach-Object { $_.Matches[0].Groups[1].Value }
    $funcs = (Select-String -Path (Join-Path $out 'ppc_func_mapping.cpp') -Pattern '^\s*\{ 0x[0-9A-F]+, ').Count
    $sub0  = (Select-String -Path (Join-Path $out 'ppc_func_mapping.cpp') -Pattern '\{ 0x0, sub_0 \}').Count
    "[$g] exit=$code  functions=$funcs  sub_0=$sub0"
    "unrecognized: $($u.Count) total, $(($u | Sort-Object -Unique).Count) distinct"
    ($u | Group-Object | Sort-Object Count -Descending | ForEach-Object { "$($_.Name)=$($_.Count)" }) -join ', '
    "switch errors: $($sw.Count) ($(($sw | Sort-Object -Unique).Count) tables)"
    "undecodable: $(($lines | Select-String 'Unable to decode').Count)"
    # Instruction forms the recompiler knows only partly: each is a breakpoint in the generated code,
    # which stops the game when it is reached.
    $traps = (Select-String -Path (Join-Path $out '*.cpp') -Pattern '__builtin_debugtrap|__builtin_trap').Count
    "traps in generated code: $traps"
    $other = $lines | Where-Object { $_ -notmatch 'Unrecognized instruction|Switch case at|Unable to decode' }
    if ($other) { "other output:"; $other | Select-Object -First 10 }
}
