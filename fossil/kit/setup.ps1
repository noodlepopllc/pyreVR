<#
Bootstraps local Fossil history and a ticket board in the current project. Run from the project
root after copying the fossil\ folder in. Idempotent: re-running it will not redo finished steps.

    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\setup.ps1 -ProjectName comic_creator

Creates fossil\<name>.fossil, .fossil-settings\ignore-glob, the identity settings, a first
check-in on trunk, a develop branch, and the ticket schema documented in NOTES.md.
On a machine where script execution is Restricted, either use the -ExecutionPolicy Bypass form
above or run once: Set-ExecutionPolicy -Scope CurrentUser RemoteSigned
#>
param(
    [Parameter(Mandatory = $true)][string]$ProjectName,
    [string]$User = "todd",
    [switch]$SkipFirstCommit
)

$ErrorActionPreference = "Stop"
$root = (Get-Location).Path
$kit = Join-Path $root "fossil\kit"
$fossil = Join-Path $root "fossil\fossil.exe"
$db = Join-Path $root "fossil\$ProjectName.fossil"

function Invoke-Fossil {
    # Write commands must never be piped through Select-Object -First: closing the pipe early
    # kills fossil mid-transaction and the queued events are lost.
    param([Parameter(ValueFromRemainingArguments = $true)][string[]]$FossilArgs)
    $out = & $fossil @FossilArgs 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw ("fossil {0} failed (exit {1}): {2}" -f $FossilArgs[0], $LASTEXITCODE, ($out -join " | "))
    }
    return $out
}

function Invoke-FossilQuiet {
    # For statements that may legitimately fail (a repeated ALTER TABLE). fossil writes its errors
    # to stderr, which under ErrorActionPreference=Stop would abort the script instead.
    param([Parameter(ValueFromRemainingArguments = $true)][string[]]$FossilArgs)
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "SilentlyContinue"
    & $fossil @FossilArgs 2>&1 | Out-Null
    $ok = ($LASTEXITCODE -eq 0)
    $ErrorActionPreference = $prev
    return $ok
}

function Test-FossilCheckout {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "SilentlyContinue"
    & $fossil status 2>&1 | Out-Null
    $ok = ($LASTEXITCODE -eq 0)
    $ErrorActionPreference = $prev
    return $ok
}

if (-not (Test-Path $fossil)) { throw "fossil\fossil.exe not found - run this from the root of the project that holds the copied fossil\ folder." }
if (-not (Test-Path (Join-Path $root ".gitignore"))) { Write-Warning "No .gitignore here. fossil does not read git's file: write .fossil-settings\ignore-glob before committing anything." }

"== $ProjectName : local fossil setup =="
"root: $root"

# ---- 1. repository database -------------------------------------------------
if (-not (Test-Path $db)) {
    Invoke-Fossil init $db *> $null
    "  created fossil\$ProjectName.fossil"
} else {
    "  repo database already exists"
}

# ---- 2. checkout ------------------------------------------------------------
if (Test-FossilCheckout) {
    "  checkout already open (fossil answers for this tree)"
} elseif (Test-Path (Join-Path $root ".git")) {
    # --keep leaves the files on disk. Never --force with a fresh database over a real tree:
    # that overwrites your working files from an empty repository.
    Invoke-Fossil open $db --nested --keep *> $null
    "  opened nested checkout alongside git"
} else {
    Invoke-Fossil open $db --keep *> $null
    "  opened checkout"
}

# ---- 3. ignore list ---------------------------------------------------------
$ig = Join-Path $root ".fossil-settings\ignore-glob"
if (-not (Test-Path $ig)) {
    New-Item -ItemType Directory -Force -Path (Join-Path $root ".fossil-settings") *> $null
    Copy-Item (Join-Path $kit "templates\ignore-glob") $ig
    "  wrote .fossil-settings\ignore-glob from the template"
} else {
    "  .fossil-settings\ignore-glob already present (kept as is)"
}
$extras = @(Invoke-Fossil extras)
$leak = @($extras | Where-Object { $_ -match "(^|/)(\.venv|venv|node_modules|models|__pycache__)(/|$)" })
if ($leak.Count -gt 0) {
    throw "ignore-glob is not filtering tooling folders ($($leak.Count) candidates, e.g. $($leak[0])). Fix it before the first check-in."
}
"  {0} untracked files visible to fossil" -f $extras.Count

# ---- 4. identity ------------------------------------------------------------
Invoke-Fossil setting user $User *> $null
# project-name is not a "fossil setting"; it is a row in the config table, and a fresh init may
# leave it unset. UPDATE alone matches nothing when the row is absent, so insert it if missing.
Invoke-FossilQuiet sql "UPDATE config SET value='$ProjectName' WHERE name='project-name'" | Out-Null
Invoke-FossilQuiet sql "INSERT INTO config(name,value) SELECT 'project-name','$ProjectName' WHERE NOT EXISTS(SELECT 1 FROM config WHERE name='project-name')" | Out-Null
"  name=" + ((Invoke-Fossil sql "SELECT value FROM config WHERE name='project-name'") -join "") + " user=$User"

# ---- 5. first check-in ------------------------------------------------------
if (-not $SkipFirstCommit) {
    # Count check-ins, not files: "fossil ls" lists the PENDING version, so staged-but-uncommitted
    # files make it look like a commit already happened.
    $raw = & $fossil sql "SELECT count(*) FROM event WHERE type='ci'" 2>$null
    $checkins = 0
    if ($raw) { $checkins = [int](@($raw)[0]) }
    if ($checkins -le 1) {
        Invoke-Fossil addremove *> $null
        # Hold binaries out of the bootstrap check-in and report them: the decision to version a
        # binary stays deliberate. "fossil add <path>" includes one after looking at it.
        $nonText = @(powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $kit "check-committable.ps1") -ListNonText)
        foreach ($b in $nonText) { Invoke-FossilQuiet forget $b | Out-Null }
        if ($nonText.Count -gt 0) {
            "  held back {0} non-text file(s):" -f $nonText.Count
            foreach ($b in $nonText) { "    $b" }
        }
        $staged = @(Invoke-Fossil changes)
        if ($staged.Count -eq 0) { throw "addremove queued nothing. Check .fossil-settings\ignore-glob and 'fossil pending' for stuck events." }
        $msg = Join-Path $env:TEMP "fossil_bootstrap_$ProjectName.txt"
        Set-Content -Path $msg -Encoding ascii -Value "bootstrap: local fossil history for $ProjectName`r`n`r`nSource-only initial check-in. Publishing to the git remote stays a squash commit; see fossil/kit/NOTES.md."
        # --no-warnings: a CRLF prompt with no stdin answers "N" and silently abandons the commit.
        Invoke-Fossil ci -M $msg --no-warnings *> $null
        Remove-Item $msg -ErrorAction SilentlyContinue
        "  first check-in: {0} files" -f $staged.Count
    } else {
        "  repository already has history ($checkins check-ins) - leaving it alone"
    }
}

# ---- 6. branches ------------------------------------------------------------
if (@(Invoke-Fossil branch) -notcontains "develop") {
    Invoke-Fossil branch new develop trunk *> $null
    "  created branch develop"
}
Invoke-Fossil update develop *> $null
"  on branch develop"

# ---- 7. ticket schema -------------------------------------------------------
# One ticket table; extra columns are ours. Re-running is fine: an ALTER that repeats errors and
# is ignored, and the reports are replaced rather than duplicated.
$sql = Get-Content (Join-Path $kit "templates\ticket-schema.sql") -Raw
foreach ($stmt in ($sql -split ";\s*\r?\n")) {
    $one = ($stmt -split "\r?\n" | Where-Object { $_ -notmatch "^\s*--" }) -join " "
    if ($one.Trim().Length -eq 0) { continue }
    $ok = Invoke-FossilQuiet sql $one
    if (-not $ok) { "  skipped (already present or not applicable): " + $one.Substring(0, [Math]::Min(60, $one.Length)) }
}
$cols = @(Invoke-Fossil ticket list fields)
"  ticket fields: " + ($cols -join " ")

"== done =="
""
'  commit:  .\fossil\fossil.exe ci -m "message"'
'  board:   .\fossil\fossil.exe ticket show "Open by stage"'
'  ui:      .\fossil\fossil.exe ui'
