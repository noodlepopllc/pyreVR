<#
Append one timestamped line to a ticket's work log.

    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-log.ps1 -To 1a78f86122 -Note "harness written, selftest renders 1 panel in 41 s"
    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-log.ps1 -To 1a78f86122 -Result "selftest ok: 672x1120, 27 s, 4.0 GB peak, text exact"
    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-log.ps1 -To 1a78f86122            # show the log

A line is a fact, not a narrative: what was done and what happened. -Result is the summary the
close gate looks for, so finish a ticket with one before closing it. Logging also moves an open
ticket to doing, because a board that never changes is a board that lies.

The log is written with "fossil ticket set <uuid> log <value> --quote", and that detail is load
bearing. Two verified facts about it:

  - Writing the column with raw SQL (fossil sql "UPDATE ticket SET log=...") LOOKS successful and
    is then thrown away: the next "fossil ticket change" rebuilds the row from its artifact, which
    knows nothing about the SQL write. Observed twice, including a ticket closed straight after
    logging, which erased the log that had just been printed.
  - "ticket set" goes through the ticket machinery, so the write becomes a change artifact: it
    survives later status changes and shows up in the ticket's history in the web UI.

Value encoding for --quote: backslash, space, tab, CR and LF are escaped as \\ \s \t \r \n.
#>
param(
    [Parameter(Mandatory = $true)][string]$To,
    [string]$Note,
    [string]$Result,
    [switch]$Show
)

$ErrorActionPreference = "Continue"
# fossil finds the repo from the checkout directory, and "fossil --repo X sql ..." does not work
# for the sql subcommand, so cd to the project root like the other kit scripts do.
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$fossil = Join-Path (Split-Path $PSScriptRoot -Parent) "fossil.exe"
Set-Location $root

function Sql([string]$q) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "SilentlyContinue"
    $out = & $fossil sql $q 2>&1
    $ErrorActionPreference = $prev
    return $out
}

function Get-Log([string]$uuid) {
    # one row in, one array element out: newlines become a marker so nothing is joined wrongly
    ((Sql "SELECT replace(replace(log,char(13),''),char(10),'<NL>') FROM ticket WHERE tkt_uuid='$uuid'") -join "") -replace '<NL>', "`n"
}

function ConvertTo-Quoted([string]$s) {
    ($s -replace '\\', '\\\\' -replace ' ', '\s' -replace "`r", '\r' -replace "`n", '\n' -replace "`t", '\t')
}

$uuid = (Sql "SELECT tkt_uuid FROM ticket WHERE tkt_uuid LIKE '$To%' OR substr(tkt_uuid,1,10)='$To'") | Select-Object -First 1
if (-not $uuid) { Write-Error "no ticket matching '$To'"; exit 1 }

if ($Show -or (-not $Note -and -not $Result)) {
    "log for " + (Sql "SELECT title FROM ticket WHERE tkt_uuid='$uuid'")
    Get-Log $uuid
    exit 0
}
if (-not $Note -and -not $Result) { throw "nothing to log: pass -Note or -Result" }

# In-progress first: an open ticket with a log line is a lie about the board.
$status = (Sql "SELECT COALESCE(status,'') FROM ticket WHERE tkt_uuid='$uuid'").Trim()
if ($Note -and $status -eq 'open') {
    & $fossil ticket set $uuid status doing 2>&1 | Out-Null
    if ((Sql "SELECT status FROM ticket WHERE tkt_uuid='$uuid'").Trim() -eq 'doing') { "status: open -> doing" }
    else { Write-Warning "status did not move to doing (reads: $(Sql "SELECT status FROM ticket WHERE tkt_uuid='$uuid'"))" }
}

$stamp = Get-Date -Format 'HH:mm'
$line = if ($Result) { "RESULT $(Get-Date -Format 'yyyy-MM-dd HH:mm'): $Result" } else { "${stamp}: $Note" }
$old = Get-Log $uuid
$new = if ($old.Trim().Length -eq 0) { $line } else { $old.TrimEnd() + "`n" + $line }

# log is the structured record the scripts read; icomment is the same line as this change's remark,
# which is the only part of a change the stock Fossil ticket view and History page render. Verified:
# a custom column written without icomment is invisible in the UI, so a ticket looks untouched even
# when it is full of logged work. If the ticket UI is ever rewritten, render log and drop this pairing.
$out = & $fossil ticket set $uuid log (ConvertTo-Quoted $new) icomment (ConvertTo-Quoted $line) --quote 2>&1
if ($LASTEXITCODE -ne 0 -or ($out -join "") -notmatch 'succeeded') {
    Write-Error "could not write the log: $($out -join ' ')"
    exit 1
}
$back = Get-Log $uuid
if ($back -notmatch [regex]::Escape($line)) { throw "log written but the new line does not read back - check manually" }
"logged: $line"
