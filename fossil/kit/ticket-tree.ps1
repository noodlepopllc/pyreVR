<#
Requirement / child ticket helper. Fossil has no parent-child tickets, so the relationship is one
column: a ticket whose "parent" field holds another ticket's uuid is a child, and a ticket with
type=requirement is a parent. This script reads that and enforces the rule:

    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-tree.ps1 -Show 3f2a
    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-tree.ps1 -Close 3f2a
    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-tree.ps1 -List

-Close refuses to close a requirement while any child is not done or wontfix. Closing a child with
unfinished siblings is allowed; closing the parent is what needs all of them.
#>
param(
    [switch]$List,
    [string]$Show,
    [string]$Close,
    [switch]$Force
)

$ErrorActionPreference = "Continue"
$kit = $PSScriptRoot
$root = Split-Path $kit -Parent
$fossil = Join-Path (Split-Path $kit -Parent) "fossil.exe"
Set-Location $root

function Sql([string]$q) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "SilentlyContinue"
    $out = & $fossil sql $q 2>&1
    $ErrorActionPreference = $prev
    return $out
}

function Resolve-Uuid([string]$prefix) {
    $rows = @(Sql "SELECT tkt_uuid FROM ticket WHERE tkt_uuid LIKE '$prefix%' OR substr(tkt_uuid,1,10)='$prefix'")
    if ($rows.Count -eq 0) { throw "no ticket matches '$prefix'" }
    if ($rows.Count -gt 1) { throw "$prefix matches $($rows.Count) tickets - use a longer prefix" }
    return $rows[0]
}

function Children([string]$uuid) {
    $rows = @(Sql "SELECT substr(tkt_uuid,1,10)||'|'||COALESCE(type,'')||'|'||COALESCE(status,'')||'|'||COALESCE(title,'') FROM ticket WHERE parent LIKE '$uuid%' ORDER BY tkt_mtime")
    $out = @()
    foreach ($r in $rows) {
        $parts = $r -split '\|', 4
        $out += [pscustomobject]@{ Id = $parts[0]; Type = $parts[1]; Status = $parts[2]; Title = $parts[3] }
    }
    return $out
}

function Show-Tree([string]$prefix) {
    $uuid = Resolve-Uuid $prefix
    $head = @(Sql "SELECT substr(tkt_uuid,1,10)||'|'||COALESCE(type,'')||'|'||COALESCE(status,'')||'|'||COALESCE(title,'') FROM ticket WHERE tkt_uuid='$uuid'")
    if (-not $head) { throw "ticket $uuid vanished" }
    $h = $head[0] -split '\|', 4
    # Write-Host, not bare strings: the caller reads the return value, and anything written to the
    # success stream here would end up inside it.
    Write-Host ("{0}  [{1}]  {2}  {3}" -f $h[0], $h[1], $h[2].PadRight(8), $h[3])
    $kids = @(Children $uuid)
    if ($kids.Count -eq 0) {
        Write-Host "   (no children - work this ticket directly)"
    }
    $open = 0
    foreach ($k in $kids) {
        if ($k.Status -notin @('done', 'wontfix')) { $open++ }
        $mark = if ($k.Status -in @('done', 'wontfix')) { 'x' } else { '-' }
        Write-Host ("    {0} {1}  [{2}]  {3}" -f $mark, $k.Id, $k.Status.PadRight(8), $k.Title)
    }
    if ($kids.Count -gt 0) {
        Write-Host ""
        if ($open -eq 0) { Write-Host "all $($kids.Count) children complete - the requirement may be closed." }
        else { Write-Host "$open of $($kids.Count) children still open - the requirement stays open." }
    }
    return @{ Uuid = $uuid; Id = $h[0]; Type = $h[1]; Status = $h[2]; Kids = $kids; Open = $open }
}

if ($List) {
    "requirements and their children:"
    ((& $fossil ticket show "Requirements and their children" 2>$null) | Select-Object -Skip 1) -join "`n"
    ""
    "unfinished work under a requirement:"
    ((& $fossil ticket show "Unfinished work under a requirement" 2>$null) | Select-Object -Skip 1) -join "`n"
    exit 0
}
if ($Show) { Show-Tree $Show | Out-Null; exit 0 }
if ($Close) {
    $t = Show-Tree $Close
    if ($t.Type -eq 'requirement' -or $t.Kids.Count -gt 0) {
        if ($t.Open -gt 0 -and -not $Force) {
            ""
            "refusing to close: $($t.Open) child ticket(s) are not done. Finish them, or pass -Force with a reason in the ticket."
            exit 1
        }
    }
    # A closed ticket must say what happened, not just that it is done.
    $log = (@(Sql "SELECT COALESCE(log,'') FROM ticket WHERE tkt_uuid='$($t.Uuid)'") -join "`n")
    if ($log -notmatch "(?m)^RESULT " -and -not $Force) {
        ""
        "refusing to close: no RESULT summary in the log. Add one line of what you did and what the results were:"
        '  ticket-log.ps1 -To ' + $t.Id + ' -Result "3 seeds at 1280 px: 2 of 3 exact, cap height 21.4 px / 2.5 mm, 41 s per panel"'
        exit 1
    }
    # Say what the close means, in the one field the stock ticket view renders. Without this the
    # ticket silently flips to done in the UI with nothing to explain it.
    $summary = ""
    foreach ($l in ($log -split "`n")) {
        if ($l -match '^RESULT\s+(.*)$') { $summary = $Matches[1] }
    }
    if ($summary.Length -gt 480) { $summary = $summary.Substring(0, 480) }
    if (-not $summary) { $summary = "closed" }
    $q = $summary -replace '\\', '\\\\' -replace ' ', '\s' -replace "`r", '\r' -replace "`n", '\n' -replace "`t", '\t'
    & $fossil ticket set $t.Uuid status done icomment $q --quote 2>&1 | Out-Null
    "closed $($t.Id)"
    exit 0
}
"usage: -List | -Show <prefix> | -Close <prefix> [-Force]"
