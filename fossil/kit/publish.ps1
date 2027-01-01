<#
Publish this checkout to the git remote as ONE squash commit, the way we agreed: fossil holds the
granular local history, GitHub gets a high-level feature/bugfix summary.

    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\publish.ps1 -Draft
    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\publish.ps1 -Message "Lettering: numeric bubble planner, tail geometry, driver gate"

-Draft prints the fossil check-ins since the last publish so the message can be written from real
history instead of memory. -Message does the commit and push, then moves the fossil tag
"published" to the current check-in so the next -Draft is exactly the delta.
#>
param(
    [string]$Message,
    [string]$Branch = "main",
    [string]$Remote = "origin",
    [switch]$Draft,
    [switch]$DryRun
)

# Native commands write diagnostics to stderr; "Stop" would make any of them fatal. Exit codes are
# checked explicitly instead, and real failures throw.
$ErrorActionPreference = "Continue"
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw "git is not on PATH - cannot publish." }
$kit = $PSScriptRoot
$fossilDir = Split-Path $kit -Parent
$root = Split-Path $fossilDir -Parent
$fossil = Join-Path $fossilDir "fossil.exe"
Set-Location $root

function Invoke-Git([string[]]$gargs) {
    $out = & git @gargs 2>&1
    if ($LASTEXITCODE -ne 0) { throw ("git {0} failed: {1}" -f ($gargs -join " "), ($out -join " | ")) }
    return $out
}

if (-not (Test-Path (Join-Path $root ".git"))) { throw "no git repository here - publishing needs one (git init -b $Branch ; git remote add $Remote <url>)." }

# ---- what would go out, from fossil's point of view ------------------------
$sql = "SELECT datetime(e.mtime) || '  [' || substr(b.uuid,1,10) || ']  ' || COALESCE(e.comment,'') FROM event e JOIN blob b ON b.rid=e.objid WHERE e.type='ci' AND datetime(e.mtime) > IFNULL((SELECT value FROM config WHERE name='last-publish'),'1970-01-01 00:00:00') ORDER BY e.mtime"
$delta = @(& $fossil sql $sql 2>$null)
$mark = (& $fossil sql "SELECT value FROM config WHERE name='last-publish'" 2>$null) -join ""
if ($Draft) {
    if (-not $mark) {
        "no publish point recorded yet - everything in history is unpublished. The first message should describe the whole system."
        $delta = @(& $fossil sql "SELECT datetime(e.mtime) || '  [' || substr(b.uuid,1,10) || ']  ' || COALESCE(e.comment,'') FROM event e JOIN blob b ON b.rid=e.objid WHERE e.type='ci' ORDER BY e.mtime")
    } elseif ($delta.Count -eq 0) {
        "nothing since the last publish ($mark) - the remote already holds this history."
        (Invoke-Git @("status", "--short")) -join "`n"
        exit 0
    } else {
        "since the last publish point ($mark):"
    }
    "fossil history since the last publish ($($delta.Count) check-ins):"
    $delta -join "`n"
    ""
    "write one line per theme - features added, bugs fixed - then re-run with -Message."
    "changed files since your last commit:"
    (Invoke-Git @("status", "--short")) -join "`n"
    exit 0
}
if (-not $Message) { throw "nothing to do: pass -Draft to see the delta, or -Message to publish." }

# ---- guards ----------------------------------------------------------------
& $fossil status *> $null
if ($LASTEXITCODE -eq 0) {
    $dirty = @(& $fossil changes 2>$null)
    if ($dirty.Count -gt 0) {
        Write-Warning "fossil has $($dirty.Count) uncommitted changes. Commit them locally first, or the work is in git but not in your history."
    }
}
powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $kit "check-committable.ps1") -Strict
if ($LASTEXITCODE -ne 0) { throw "check-committable.ps1 rejected the file set. Resolve it before publishing." }

Invoke-Git @("add", "-A")
$staged = @(Invoke-Git @("diff", "--cached", "--name-only"))
if ($staged.Count -eq 0) { "nothing staged - working tree already matches $Remote/$Branch. Nothing to publish." ; exit 0 }
"publishing $($staged.Count) files as one squash commit to $Remote/$Branch"
foreach ($s in $staged) { "  $s" }
if ($DryRun) { "`n-DryRun: stopping before the commit." ; Invoke-Git @("reset") *> $null ; exit 0 }

# ---- do not publish over someone else's work -------------------------------
Invoke-Git @("fetch", $Remote) *> $null
$remoteCount = Invoke-Git @("rev-list", "--count", "$Remote/$Branch")
$ours = Invoke-Git @("rev-list", "--count", "HEAD")
$behind = Invoke-Git @("rev-list", "--count", "HEAD..$Remote/$Branch")
if ([int]$behind -gt 0) {
    Invoke-Git @("reset") *> $null
    throw "$Remote/$Branch has $behind commit(s) we do not have. Reconcile by hand (git pull --rebase or re-do the squash on top); never --force."
}

Invoke-Git @("commit", "-m", $Message) | Out-Null
$sha = Invoke-Git @("rev-parse", "--short", "HEAD")
Invoke-Git @("push", $Remote, "HEAD:$Branch") | Out-Null
"pushed $sha to $Remote/$Branch"

# ---- remember the point we published from ---------------------------------
# A fossil tag looks like the natural marker but cannot be resolved back to a check-in in this
# build ("fossil tag add published <hash>" attached the tag to an unrelated artifact), so the
# publish point is stored as a repo config row and read back to prove it landed.
$now = ((& $fossil sql "SELECT datetime('now')" 2>$null) -join "").Trim()
if (-not $now) { Write-Warning "fossil did not return a time - the publish point is not recorded."; exit 0 }
& $fossil sql "DELETE FROM config WHERE name='last-publish'" 2>&1 | Out-Null
& $fossil sql "INSERT INTO config(name,value) VALUES('last-publish','$now')" 2>&1 | Out-Null
$seen = ((& $fossil sql "SELECT value FROM config WHERE name='last-publish'" 2>$null) -join "").Trim()
if ($seen -eq $now) {
    "publish point recorded at $seen - next -Draft is exactly this delta."
    # also leave a human-readable marker in the timeline; harmless if it is not resolvable
    & $fossil tag add published HEAD 2>&1 | Out-Null
} else {
    Write-Warning "could not record the publish point; -Draft will list all history until you set it: fossil sql ""INSERT INTO config(name,value) VALUES('last-publish','<datetime>')"""
}


