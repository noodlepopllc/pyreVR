# Local version control kit (Fossil) + git publishing

Copy this `fossil\` folder into a new project and run `setup.ps1` from that project's root: the
project gets local Fossil history and a ticket board. Git stays as it was - the remote is GitHub
and the history there is squash commits.

```powershell
# every command below needs Bypass the first time, or set the policy once:
Set-ExecutionPolicy -Scope CurrentUser RemoteSigned
powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\setup.ps1 -ProjectName my_project
```

## The arrangement

```
project/                     <- ONE working tree, two systems looking at it
  .git/                      <- git metadata, used only for publishing
  .fossil-settings/
    ignore-glob              <- what fossil must not see
  fossil/
    fossil.exe               <- the tool (not versioned)
    <name>.fossil            <- the repo database (not versioned, stays on this machine)
    kit/                     <- this folder: notes + scripts (versioned, the kit needs history too)
  <source>                   <- the files both systems track
```

- **Fossil is day-to-day**: every working commit, plus the ticket board. Local, private.
- **git is the publishing channel**: occasional **squash** commits with a high-level feature and
  bugfix summary. GitHub never sees the granular history.
- Fossil started fresh here on purpose: git history already exists on GitHub and a second copy
  buys nothing. `fossil import --git` is the escape hatch if that ever changes.

## First time in a new project

1. Copy `fossil\` in, then **delete `fossil\<previous-project>.fossil`** - that database belongs to
   the project you copied from. `fossil.exe` and `kit\` are the parts that carry over.
2. Write `.gitignore` (source only).
3. `powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\setup.ps1 -ProjectName <name>`
4. Read what it printed before accepting anything.

What `setup.ps1` does, in order: creates the database, opens the checkout (`--nested` when a `.git`
is present, always `--keep` so your files are never overwritten), copies the ignore template, sets
`user` and `project-name`, stages everything not ignored, **holds back every non-text file and
lists it**, commits the rest on trunk, branches `develop`, and installs the ticket schema.

Held-back files are not ignored and not forgotten - they are simply not in the first check-in yet.
Look at each one, then `fossil add <path>` the ones that are content (a docs screenshot) and add an
ignore line for the folders that produced the ones that are artifacts.

Verified end to end on a scratch project: 8 text files committed, `pages/page_01.png` and
`docs/screenshot.png` held back, `.venv` never visible, ticket fields and reports live.

## Day to day

```powershell
$f = ".\fossil\fossil.exe"
& $f status                        # what changed
& $f extras                        # new files that are not ignored and not yet added
& $f addremove                     # stage new and deleted files
& $f diff                          # review before committing
& $f ci -m "what and why"          # one-line message
& $f ci -M path\to\msg.txt --no-warnings    # multi-paragraph message (see gotchas)
& $f timeline -n 15                # history.  -n is the count, -t is a TYPE filter
& $f timeline -n 20 -t ci          # check-ins only
& $f timeline -n 5 -p tools/       # one path only
& $f undo                          # roll back the last commit
& $f ui                            # browser UI: timeline, tickets, browse, diff
```

Branches: `trunk` stable, `develop` where work happens.

```powershell
& $f branch                                  # list, * marks current
& $f update develop                          # switch
& $f branch new feature/grid-merge trunk     # branch off trunk
& $f merge feature/grid-merge develop        # bring it back
```

## Tickets

### Evidence that is not a file

Renders are binaries and binaries are not versioned here, but a measurement is worthless if nobody
can see it. So renders go on the ticket as **attachments**, which live in the repository database,
not the checkout - the ticket page grows an "Attachments" section with a download link.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\ticket-attach.ps1 `
    -To 1a78f86122 -File studies\sensenova\renders\a1_p3_2_s42.png -Note "both strings exact"
```

Why it is staged through a wiki page instead of attaching directly: see the verified facts below -
`fossil attachment add` refuses tickets, and this build's HTTP attach form cannot write at all.

### A page per requirement, not a page per artifact

Artifacts read better collected: one wiki page per requirement, holding every render with the
numbers and a link back to the ticket that produced it. A ticket is a snapshot of one piece of
work; a wiki page is the living document. `studies/sensenova/publish.py` is the example: it builds
the page whole from `traceability.csv` (requirement side) + `results/measurement.csv` (evidence
side), so the page cannot drift from the data and re-running is idempotent.

Two fossil facts make that work, both verified here:

- **`fossil wiki create|commit` needs the body on stdin and needs `-M`.** The `?FILE?` argument is
  accepted but ignored, and a page committed without `-M` gets no type line in its artifact header,
  so the renderer serves it as text/plain and shows the markup verbatim. Pass
  `-M text/html` and emit HTML: tables, real `<a href="/tktview/...">` links, and inline images all
  render. Fossil wiki markup is a poor target for generated pages anyway (line-start directives
  plus CRLF normalisation on store = run-on paragraphs).
- **Inline images come from `/attachimage/<filename>?page=<page>&file=<filename>`**, which serves
  the page's attachment (200, image/png, byte-identical). Attach with
  `fossil attachment add <page> <file>` - no staging needed when the target is a wiki page, since
  that is exactly what the command is for.

Deleting a stray page has no CLI command: `UPDATE tagxref SET tagid=0 WHERE tagid=<id>`, then delete
the `tag` row named `wiki-<name>`.
### Where the work log lives

Two fields, written together by `ticket-log.ps1`, because one of them alone is invisible:

- `log` — the structured record: one timestamped line per action, ending with a `RESULT` line that
  the close gate in `ticket-tree.ps1 -Close` requires. Scripts read this column.
- `icomment` — the same line, as the change's remark. **This is the only part of a ticket change the
  stock Fossil UI renders**, in the ticket's "User Comments" block and on its History page. Verified
  by reading `http://localhost:8080/tktview/<id>`: a custom column written without `icomment` shows
  up nowhere, so a ticket full of logged work looks untouched.

So: `log` for machines and the eventual UI, `icomment` for humans today. If the ticket UI is ever
rewritten, render `log` directly and drop the pairing.

```powershell
$t = ".\fossil\fossil.exe ticket"
& $t add title "bubble tails cross into the next panel" type bugfix status open subsystem lettering page p07 comment "repro: issue_X page 07"
& $t change <id-or-prefix> status doing        # field VALUE pairs, NOT field=value
& $t change <id-or-prefix> verify "_quality.py planner"
& $t show "Open by stage"                      # report 5, installed by setup.ps1
& $t show "Needs verification"                 # report 6, done but no evidence recorded
& $t show "All Tickets" "status = 'blocked'"   # any WHERE on the report's own columns
& $t show "All Tickets" "subsystem = 'lettering'"
& $t history <id-or-prefix>                    # full field-by-field record, newest first
```

Every successful `add` prints `ticket add succeeded for <uuid>` - **read the uuid off that line**.
Never wrap the call in `$(...)`: the ticket is created anyway and the uuid is lost with the
captured stream, so later `change`/`set` calls hit whichever ticket the prefixes happen to match.
Observed 2026-12-31: two tickets received each other's work logs, and only
`ticket show "All Tickets"` gave it away. One bare call per ticket.

`log` is **not created by `templates\ticket-schema.sql`** - setup adds `stage`, `page`, `verify`,
`parent`, but not the `log` column `ticket-log.ps1` writes, and `ticket list fields` shows no `log`
on a fresh setup until it exists. Run once after `setup.ps1`, before logging anything:
`fossil sql "ALTER TABLE ticket ADD COLUMN log TEXT"`. To correct a log line by hand, write the two
fields with two `ticket set` commands: `icomment` is a **field**, not a flag - appending
`--icomment <text>` to a set fails the whole command with `unknown field name '--icomment'` and
writes nothing.

A report filter can only see the columns that report prints (`#`, `mtime`, `type`, `status`,
`subsystem`, `title`, ...), not raw ticket columns: `show "All Tickets" "tkt_uuid LIKE 'x%'"`
errors with *no such column*. Filter on status/subsystem/title and use `history` for a record.

### Requirements and children

Fossil has **no ticket dependencies** - verified, nothing in the ticket CLI or the binary links
tickets. So the relationship is data: a ticket whose `parent` holds another ticket's uuid is a
child, and `type = requirement` marks a ticket that is a requirement rather than a unit of work.

```powershell
# the requirement: type requirement, no parent, and its verify names the evidence that closes it
& $t add title "Feasibility: X vs Y" type requirement status open subsystem tools comment "..."

# the work: each child carries the parent's uuid
& $t add title "Measure arm A" type task status open parent 9b2710ff2070a62d8dd83e3c0e2959f6e1a8e8db comment "..."

$t = ".\fossil\fossil.exe"
& (Join-Path $PWD "fossil\kit\ticket-tree.ps1") -List              # every requirement, open counts
& (Join-Path $PWD "fossil\kit\ticket-tree.ps1") -Show 9b2710ff20   # one requirement and its children
& (Join-Path $PWD "fossil\kit\ticket-tree.ps1") -Close 9b2710ff20  # refuses while a child is open
```

The rule the script enforces: **a requirement closes only when every child is `done` or `wontfix`.**
`-Close` exits 1 and says how many are left. A child can be closed any time - the gate is only on
the parent. `-Force` exists for the rare "we are abandoning this", and then the reason belongs in
the requirement's `resolution`, not in a flag.

Why a requirement instead of one big ticket: the requirement holds the decision and the thresholds,
the children hold the work and each carries its own `verify`. A requirement whose children are done
but whose verdict is blank is not finished - check `verify` before believing `done`.

One ticket table; `subsystem` carries the pipeline stage so the whole board is one query.

| field | meaning |
|---|---|
| `title` | one line: the observable problem, or the change wanted |
| `type` | `requirement` \| `feature` \| `bugfix` \| `task` \| `quality` - `requirement` means "this gates on children" |
| `status` | `open` \| `doing` \| `blocked` \| `done` \| `wontfix` |
| `subsystem` | area: `lettering` `planner` `renderer` `driver` `chars` `pages` `tools` `repo` `docs` |
| `parent` | uuid of the requirement this ticket is part of; empty for a requirement or a standalone ticket |
| `page` | pages the symptom shows on, e.g. `p07,p08` |
| `foundin` | issue folder or version where it appeared |
| `severity` | `blocker` \| `major` \| `minor` |
| `resolution` | **cause + fix** for a bug - never restates the title; `N/A - <why>` if none |
| `verify` | command or evidence proving it is fixed. **Not `done` until this is filled and fresh** |
| `comment` | symptom, repro, what was tried, what to try next |

The rule that keeps the board worth reading: a bug's `resolution` says **what made it wrong**, and
`verify` is something a future session can re-run. "Looks fine now" is not a close.

## What gets versioned

Text by default, and **we decide case by case** - no clever rules. `ignore-glob` holds system
level noise only: the other VCS's metadata, interpreters and installed packages, downloaded
weights, caches, scratch, logs, locks, local databases, editor state, and fossil's own binary and
database. Everything the project produces gets judged when it shows up.

Deliberate exceptions: **a screenshot or a docs image is content** and belongs in history. That is
why there are no blanket extension rules - see the negation gotcha below.

Before committing or publishing, look at the set:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\check-committable.ps1
```

It lists every versioned or staged file that is not text, plus oversized text files, and says
where each came from. `-Strict` fails on the entries that would be **new** to the commit;
`publish.ps1` uses it so an artifact cannot sneak into a public squash commit. Already-versioned
binaries are listed on every run and block nothing - a sound bank or a docs screenshot was decided
once, and gating on it forever would make the first publish the only one the gate could judge.

## Publishing to GitHub

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\publish.ps1 -Draft
powershell -NoProfile -ExecutionPolicy Bypass -File .\fossil\kit\publish.ps1 -Message "Lettering: numeric bubble planner, tail geometry, driver gate"
```

By hand that is:

```powershell
git add -A
git commit          # high level only: features added, bugs fixed
git push origin HEAD:main
.\fossil\fossil.exe sql "INSERT INTO config(name,value) VALUES('last-publish','$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')')"
```

Agreed rules:
- git history is squash commits, features and bugfixes at a high level, no per-commit noise.
- Record the publish point after each push so the next `-Draft` is exactly the delta.
- Never `git push --force`. If the remote moved, reconcile first.
- No git branch per fossil branch. One line goes out; branching stays local.

## Verified facts about fossil 2.28

- **Ticket attachments cannot be created over HTTP in this build, and `fossil attachment add`
  refuses tickets.** The Attach form posts `csrf`, `tkt`, `from`, `ok` and the file in field `f`, and
  fails with `Database error: not authorized: {INSERT INTO rcvfrom(uid, mtime, nonce, ipaddr)...}`
  regardless of the user's capabilities (it failed for uid 1 both with caps `s` and with `sz`), so it
  is not a permissions setting. `attachment add` accepts only wiki pages and tech notes.
  The route that works: stage the file on a wiki page (`attach-staging`, created by the kit tool on
  first use), `fossil attachment add attach-staging <file>`, then
  `UPDATE attachment SET target='<tkt_uuid>' WHERE target='attach-staging'`. `ticket-attach.ps1`
  does all three and logs the line on the ticket.
- A ticket's attachments are the rows whose `target` is the **bare tkt_uuid** - no `tkt:`/`ticket:`
  prefix, which is why the tag machinery looks them up as `'tkt-'||target`. Wiki attachments use the
  bare page name. The UI serves them at `/attachdownload/<filename>?page=<uuid>&file=<filename>`.
- `attachment.src` is the blob **uuid**, not its rid (`... JOIN blob ON src=uuid`). Storing the rid
  lists fine and 404s on download.
- A blob's uuid here is plain `sha3_256(bytes)` - no `blob n\0` prefix the way sha1 repos use, and
  blobs are stored zlib'd behind a 4-byte big-endian uncompressed-size header. Confirmed by
  computing the id by hand and watching `INSERT OR IGNORE` dedupe against the blob fossil minted
  for the same file.
- **Never write a ticket field with `fossil sql "UPDATE ticket SET ..."`.** It reports success and is
  then discarded: the next `fossil ticket set|change` rebuilds the row from the ticket artifact,
  which knows nothing about the SQL write. Observed twice, and once a ticket closed straight after
  logging, which erased the log that had just been printed to the console. Write fields with
  `fossil ticket set <uuid> <field> <value> --quote` - that goes through the ticket machinery,
  becomes a change artifact, and was verified to survive a later status change.
- `--quote` decodes `\s \t \r \n \\` in the value, which is how a multi-line value gets onto a
  command line. Escape backslash **first**, and never pre-escape a string that a helper is also
  going to escape (that is how a remark arrived as literal `\swork\slog`). The escape `\s` is
  **two characters**, so a word that starts with `s` loses its `s` into the escape: `\sound`
  logs "ound". Write `\s` + `s` + the REST of the word — exactly one doubled `s`:
  `\sscript` → " script", `\ssound` → " sound". Three s's is as wrong as one (`\ssscript`
  → " sscript"). And **read the log back after every write** (`fossil sql "SELECT log FROM
  ticket WHERE ..."`); the manglers are silent, and long values only display the first
  ~290 characters — walk the rest with `substr(log, N, M)`.
- `fossil ticket list fields` lists `log`, `page`, `parent`, `stage`, `verify` as fields, and the
  columns exist, but the built-in ticket view renders only its stock set (hash, title, status,
  type, severity, priority, subsystem, resolution, dates, Description) plus **User Comments**. There
  is no `ticket_field` table to register a new one with.
- `fossil sql "SELECT icomment FROM ticket"` fails: `icomment` lives on `ticketchng`, not `ticket`.
  Read what you wrote back through the UI or through `fossil ticket history <uuid>`.
- `fossil ci` message options are `-m|--comment` and `-M|--message-file`. **There is no `-C`.**
  A wrong option in a redirected command fails silently - check `fossil status` afterwards.
- Non-interactive `ci` **abandons the commit** on a CRLF warning ("Commit anyhow (a/c/y/N)?" with
  no stdin answers N). Use `--no-warnings`. Do NOT set `crnl-glob`/`crlf-glob` in a nested
  checkout: checkout conversion would flip working-copy line endings and git would then see every
  file as modified. Git owns the line-ending policy here.
- `fossil timeline -n N` is the count. `-t` is a **type** filter, so `-t 15` prints nothing.
- `fossil ls` counts the **pending** version, so it lies before a commit. Trust
  `fossil status` (no ADDED/EDITED lines) and `fossil timeline -n 3` to confirm a commit landed.
- There is no `!` negation in ignore-glob. Probed: `*.png` plus `!dir/shot.png` still ignores the
  file. Never write a blanket extension rule - it locks out content with no way back.
- Ignoring a tree needs the folder name, `folder/*` and `folder/**`; one of the two alone left
  files visible two levels down.
- `addremove` and `extras` skip dotfiles. `fossil add .gitignore` explicitly.
- `project-name` is not a `fossil setting`; read it with
  `fossil sql "SELECT value FROM config WHERE name='project-name'"`.
- `fossil ticket` has only `add change history list set show` - no schema subcommand. The
  `ticket` table exists after init; extra fields are `ALTER TABLE ticket ADD COLUMN`, which is
  what `templates/ticket-schema.sql` does, and they then appear in `ticket list fields`.
- The checkout marker in the tree is **`_FOSSIL_`** (plus an entry in the global config-db shown as
  `config-db:` in `fossil status`). There is no `.fossil` dotfile here. `_FOSSIL_` is not garbage:
  deleting it makes every command say *"current directory is not within an open check-out"*. It
  must be git-ignored and never removed. Recover with
  `fossil open fossil\<name>.fossil --nested --keep` then `fossil update develop` - the database
  and history are untouched, but `update` will drop a `*-original` backup next to every file it
  considers "unmanaged", so delete those (they are byte-identical) after checking.
- Detect a checkout by running `fossil status` and checking the exit code, not by looking for a
  marker file.
- `event.mtime` is stored as a Julian number, so comparing it to a `'1970-01-01'` string is always
  false. Wrap both sides: `datetime(mtime) > datetime(...)`. Check-in comments are in
  `event.comment`; hashes need `JOIN blob b ON b.rid = e.objid`.
- Tags are rows named `sym-<name>` in the `tag` table, so a query must use `tagname='sym-published'`
  while `fossil tag list` prints them without the prefix. Worse, `fossil tag add published <hash>`
  attached the tag to an artifact that was not the check-in named by that hash, so tags cannot be
  used to answer "what did we publish from". `publish.ps1` records the publish point as a repo
  config row (`last-publish`) and reads it back. If a tag ever needs removing it is
  `fossil tag cancel TAGNAME ARTIFACT-ID` - there is no `tag delete`.
- `fossil open --force` **overwrites the working tree from the database**. Over an existing tree
  with a fresh database the flags are `--nested --keep`.

## Gotchas that actually bit us

- **Never pipe a fossil write through `Select-Object -First N`.** Closing the pipe early kills
  fossil mid-transaction: `addremove | Select -First 2` printed 33 `ADDED` lines and queued none.
  Reads are safe; for writes use `*> $null` or a file, then inspect separately.
- **Never redirect a write command's output and assume success.** `ci -C file > $null 2>&1` hid
  both the bad option and the CRLF prompt. The commit never happened and the output looked fine.
- **Fossil does not read `.gitignore`.** If git ignores something and fossil does not, `addremove`
  tries to check in the world - that is how a venv and 18 MB of weights nearly landed.
- A nested checkout means `git status` and `fossil status` answer different questions. Never
  "fix" one from the other's output.
- `fossil ui` binds a localhost port; stop it with Ctrl-C rather than leaving it bound.
- Stop background pipelines before `git add -A`: a running job writes generated files
  mid-commit and the snapshot stops matching the source.
- Scripts on this machine run under Restricted policy: use
  `powershell -NoProfile -ExecutionPolicy Bypass -File script.ps1`, or set
  `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned` once.
- `fossil ci` refuses a file with **mixed** line endings, and the cause can be invisible: a CSV
  field containing a multi-line value (a model's read of an image) carries that server's CRLFs
  inside one quoted field while every row separator is LF. Fix it where the value is written, not
  by hand at commit time. A whole-file CRLF is a different complaint, answered `c` to convert.
- git's `core.autocrlf` will hand the next checkout CRLF files, and fossil will then refuse them.
  The root `.gitattributes` pins `eol=lf` for the text the tools append to (`.py`, `.csv`, `.json`),
  because this repository is a fossil checkout as well as a git worktree.
- Both systems version the same tree, so check in to fossil first and let git take the squash
  commit afterwards. A file committed to only one of them is a file that will look changed forever
  in the other.

## Two traps that cost a commit each

- ossil revert on a file you deleted **puts it back on disk**. If the deletion was also staged
  in git with git rm, the revert leaves the file sitting there as an *untracked* file, and the
  next git add -A at squash time resurrects code you meant to delete. The order that works:
  ossil rm <file> while it is still on disk, commit to fossil, then git rm for git. If you
  have already reverted, delete the file again and check git ls-files --others before squashing.
- A subagent's own summary of what it changed can be wrong by a factor of two - one reported
  "render_comic_page 682 to 600 lines" when the file went 1137 to 544. Measure the diffstat
  (git show HEAD:<path> | measure -Line against the file on disk) before repeating a number in a
  commit message, and re-run the checker rather than trusting that it was run.
- Squash-publish worked as intended 2026-12-26: develop (5 commits) -> git checkout main; git reset --hard origin/main; git merge --squash develop; git commit; git push origin main -> 6952351. Two traps: local main can sit behind origin/main (reset first or the squash commits on a stale base), and after the squash check git ls-files --others - a deleted-but-resurrected tool left untracked gets re-added by the squash commit and un-deletes the code. Return to develop afterwards so the next run does not land on main by accident.
