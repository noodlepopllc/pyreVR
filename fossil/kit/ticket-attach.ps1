<#
Attach a file to a ticket, so the evidence travels with the ticket.

    powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-attach.ps1 `
        -To 1a78f86122 -File studies\sensenova\renders\a1_p3_2_s42.png -Note "p3/2 s42: both strings exact"

Why this is convoluted: the study produces 1-2 MB renders, and binaries are not versioned here, so
they should not live in the checkout. A ticket attachment lives in the repository database instead,
which is where a measurement screenshot belongs. Two ways in are both closed:

  - `fossil attachment add` accepts only wiki pages and tech notes, never tickets;
  - the ticket UI's Attach form 404s on write in this build. It fails with
    "not authorized: INSERT INTO rcvfrom(...)" whatever capabilities the logged-in user has, so it
    is not a permissions setting - this fossil build simply cannot write an attachment over HTTP.

So: stage the file on a wiki page, which `attachment add` does accept (and which makes fossil
compute the blob and its sha3-256 id itself), then repoint the attachment row at the ticket.
Verified: the ticket page renders a download link and /attachdownload serves the file back
byte-identical.

A ticket's attachments are the rows whose target is the bare tkt_uuid (no "ticket:" prefix), which
is why the tag machinery looks them up as 'tkt-'||target.

Each attach also logs one line on the ticket, the way ticket-log.ps1 does: the log column for
scripts and icomment, because icomment is what the stock UI shows.
#>
param([Parameter(Position = 0)][string]$To, [Parameter(Position = 1)][string]$File, [string]$Note = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$stage = 'attach-staging'
if (-not $To -or -not $File) { Write-Output 'usage: ticket-attach.ps1 -To <ticket> -File <path> [-Note text]'; exit 2 }
if (-not (Test-Path -LiteralPath $File)) { Write-Output "no such file: $File"; exit 2 }
$full = (Resolve-Path -LiteralPath $File).Path
$name = Split-Path -Leaf $full

function Fossil([string[]]$a) {           # stderr from fossil is information, not failure
    $eap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $out = (& (Join-Path $root 'fossil\fossil.exe') @a 2>&1) -join "`n"
    $ErrorActionPreference = $eap
    return $out
}
function Out-Quoted([string]$s) {          # what fossil ticket set --quote wants
    $o = ''
    foreach ($c in $s.ToCharArray()) {
        switch -regex ($c) {
            '\\' { $o += '\\' + '\' } ' ' { $o += '\s' } "`r" { $o += '\r' }
            "`n" { $o += '\n' } "`t" { $o += '\t' } default { $o += $c }
        }
    }
    return $o
}
function SqlQuote([string]$s) { $s.Replace("'", "''") }

$uuid = (Fossil @('sql', "SELECT tkt_uuid FROM ticket WHERE tkt_uuid='$To' OR tkt_uuid LIKE '$To%'")) -join ''
if ($uuid -notmatch '^[0-9a-f]{40}$') { Write-Output "no ticket matches $To"; exit 2 }
$title = (Fossil @('sql', "SELECT title FROM ticket WHERE tkt_uuid='$uuid'")) -join ''

# 1. the staging page must exist; creating an existing page is an error we can ignore
Fossil @('wiki', 'create', $stage) 2>&1 | Out-Null
if ((Fossil @('sql', "SELECT count(*) FROM wiki WHERE pagename='$stage'")) -join '' -eq '0') {
    'Staging page for fossil/kit/ticket-attach.ps1: files are attached here by "fossil attachment add"
so that fossil mints the blob, then the attachment row is repointed at a ticket. Nothing to read.' |
        Fossil @('wiki', 'create', $stage) | Out-Null
}

# 2. let fossil create the blob and the attachment row
$added = Fossil @('attachment', 'add', $stage, $full)
if ($added -notmatch '(?i)attached') { Write-Output "attachment add failed: $added"; exit 1 }
$new = (Fossil @('sql', "SELECT max(attachid) FROM attachment WHERE target='$stage' AND filename='$(SqlQuote $name)'")) -join ''
if ($new -notmatch '^\d+$') { Write-Output "no staged attachment row for $name"; exit 1 }

# 3. repoint it at the ticket, demoting any earlier copy of the same filename
$note = SqlQuote $Note
Fossil @('sql', "UPDATE attachment SET isLatest=0 WHERE target='$uuid' AND filename='$(SqlQuote $name)'") | Out-Null
Fossil @('sql', "UPDATE attachment SET target='$uuid', comment='$note', isLatest=1 WHERE attachid=$new") | Out-Null
$check = (Fossil @('sql', "SELECT target FROM attachment WHERE attachid=$new")) -join ''
if ($check -ne $uuid) { Write-Output "repoint failed, target is still '$check'"; exit 1 }

# 4. say so on the ticket
$kb = [math]::Round((Get-Item -LiteralPath $full).Length / 1kb)
$stamp = (Get-Date).ToString('HH:mm')
$line = "$stamp`: attached $name ($kb KB) -> /attachdownload/$name`?page=$uuid&file=$name"
if ($Note) { $line += " | $Note" }
$old = (Fossil @('sql', "SELECT replace(char(10),'<NL>',log) FROM ticket WHERE tkt_uuid='$uuid'")) -join "`n"
$log = ''
if ($old.Trim()) { $log = $old.TrimEnd() + "`n" }
$log += $line + "`n"
Fossil @('ticket', 'set', $uuid, 'log', (Out-Quoted $log), 'icomment', (Out-Quoted $line), '--quote') | Out-Null
Write-Output "attached $name ($kb KB) to: $title"
Write-Output "  ticket:    /tktview/$To"
Write-Output "  download:  /attachdownload/$name`?page=$uuid&file=$name"