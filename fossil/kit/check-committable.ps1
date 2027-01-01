<#
Look at what is about to be versioned and report anything that is not text. Run before the first
commit of a session, and before publishing:

    .\fossil\kit\check-committable.ps1

Policy is "text by default, decided case by case". A binary is not automatically wrong - a
screenshot or a docs image is content and belongs in history - but model weights, a venv, page
art the pipeline regenerated, and a local database are not. This script only shows you the list;
it does not decide. -Strict fails on the binaries that would be NEW to the commit, which is what
publish.ps1 uses so a stray artifact cannot slip into a public squash commit, and so a binary
that was already decided once does not block every later publish too.
#>
param(
    [long]$BigBytes = 5242880,
    [switch]$Strict,
    [switch]$Quiet,
    [switch]$ListNonText   # print just the offending paths, one per line, for scripting
)

# "Stop" would turn any message fossil writes to stderr into a terminating error; exit codes are
# checked explicitly instead.
$ErrorActionPreference = "Continue"
# kit lives at <project>\fossil\kit, so the project root is two levels above this script.
$kit = $PSScriptRoot
$fossilDir = Split-Path $kit -Parent
$root = Split-Path $fossilDir -Parent
$fossil = Join-Path $fossilDir "fossil.exe"

function Test-IsBinary([string]$path) {
    try {
        $fs = [IO.File]::OpenRead($path)
        try {
            $buf = New-Object byte[] 8192
            $n = $fs.Read($buf, 0, 8192)
            for ($i = 0; $i -lt $n; $i++) { if ($buf[$i] -eq 0) { return $true } }
            return $false
        } finally { $fs.Close() }
    } catch { return $false }
}

# Everything currently versioned plus everything staged, from whichever system is present.
$targets = @{}
# Ask fossil rather than looking for a .fossil file: a nested checkout may be recorded only in
# the global config-db, and then there is no marker file in the tree to find.
& $fossil status *> $null
if ($LASTEXITCODE -eq 0) {
    foreach ($v in (& $fossil ls 2>$null)) { $targets[$v] = "versioned" }
    foreach ($line in (& $fossil changes 2>$null)) {
        if ($line -match "^(ADDED|EDITED|CONFLICT|RENAMED)\s+(.+)$") { $targets[$matches[2]] = "staged in fossil" }
    }
}
if (Test-Path (Join-Path $root ".git")) {
    foreach ($g in (& git diff --cached --name-only 2>$null)) { if ($g) { $targets[$g] = "staged in git" } }
}
if ($targets.Count -eq 0) { if (-not $Quiet) { "nothing versioned or staged" }; exit 0 }

$binary = @(); $big = @()
foreach ($rel in $targets.Keys) {
    $path = Join-Path $root ($rel -replace "/", [IO.Path]::DirectorySeparatorChar)
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
    $size = (Get-Item -LiteralPath $path).Length
    if (Test-IsBinary $path) { $binary += , @($rel, $size, $targets[$rel]) }
    elseif ($size -gt $BigBytes) { $big += , @($rel, $size, $targets[$rel]) }
}

if ($ListNonText) { foreach ($b in $binary) { $b[0] }; exit 0 }
if (-not $Quiet) { "checked {0} files" -f $targets.Count }
if ($binary.Count -gt 0) {
    "not text ({0}):" -f $binary.Count
    foreach ($b in $binary) { "  {0}  {1:N0} bytes  {2}" -f $b[0], $b[1], $b[2] }
    "  deliberate content (docs image, screenshot)? commit it. artifact? unversion it and ignore the folder it lands in."
}
if ($big.Count -gt 0) {
    "text but over {0:N0} bytes:" -f $BigBytes
    foreach ($b in $big) { "  {0}  {1:N0} bytes  {2}" -f $b[0], $b[1], $b[2] }
}
if ($binary.Count -eq 0 -and -not $Quiet) { "all text" }
# -Strict gates a publish, and what can slip into a squash commit is something NEW. A binary that is
# already versioned was looked at and decided once - a sound bank generated from a script, a docs
# screenshot - so it is reported every run and blocks none of them. Without this the gate refuses
# every publish forever, the first one having been the only one it could meaningfully judge.
$new = @($binary | Where-Object { $_[2] -like "staged*" })
if ($Strict -and $new.Count -gt 0) {
    "  blocking: {0} of {1} would be new to the commit; {2} are already versioned." -f `
        $new.Count, $binary.Count, ($binary.Count - $new.Count)
    exit 1
}
exit 0
