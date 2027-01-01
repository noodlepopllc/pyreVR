-- Ticket schema for this kit. Applied by setup.ps1 (statement by statement), or by hand with
-- fossil sql. Fossil creates the ticket table itself at init; only the extra columns and the
-- two reports are ours. Field meanings are in NOTES.md.
--
-- One ticket table on purpose: subsystem carries the pipeline stage, so the whole board is one
-- query and every report sees the same rows.

-- Safety net only: fossil init already creates this table, so this normally does nothing.
CREATE TABLE IF NOT EXISTS ticket(
  tkt_id INTEGER PRIMARY KEY,
  tkt_uuid TEXT UNIQUE,
  tkt_mtime DATE,
  tkt_ctime DATE,
  type TEXT,
  status TEXT,
  subsystem TEXT,
  priority TEXT,
  severity TEXT,
  foundin TEXT,
  resolution TEXT,
  title TEXT,
  comment TEXT
);

-- Where in the pipeline the work lives: lettering planner renderer driver chars pages tools repo docs
ALTER TABLE ticket ADD COLUMN stage TEXT;

-- Pages the symptom shows on, e.g. "p07,p08"
ALTER TABLE ticket ADD COLUMN page TEXT;

-- Command or evidence that proves it is fixed. A ticket is not done until this is filled.
ALTER TABLE ticket ADD COLUMN verify TEXT;

-- Reports occupy slots 5 and 6; setup.ps1 fills them only when empty.
INSERT OR REPLACE INTO reportfmt(rn,owner,title,mtime,cols,sqlcode,jx) VALUES(
  5, 'todd', 'Open by stage', now(), 'subsystem/status/severity/priority/what',
  'SELECT tkt_uuid AS UUID, datetime(tkt_mtime) AS Modified,
          title AS What, status, subsystem, severity, priority, page
     FROM ticket
    WHERE status NOT IN (''done'',''wontfix'')
    ORDER BY subsystem, priority, tkt_mtime DESC', '{}');

INSERT OR REPLACE INTO reportfmt(rn,owner,title,mtime,cols,sqlcode,jx) VALUES(
  6, 'todd', 'Needs verification', now(), 'subsystem/status/what',
  'SELECT tkt_uuid AS UUID, datetime(tkt_mtime) AS Modified,
          title AS What, status, subsystem, verify
     FROM ticket
    WHERE status = ''done'' AND (verify IS NULL OR verify = '''')
    ORDER BY tkt_mtime DESC', '{}');

--- Parent and child tickets ---------------------------------------------------------------
-- Fossil has no ticket dependencies (verified: the ticket CLI is add/change/history/list/set/show
-- and nothing in the binary links tickets to each other). The relationship is one column: a
-- ticket whose parent holds another ticket's uuid is a child, and type=requirement marks a parent.
-- kit/ticket-tree.ps1 reads it and refuses to close a requirement while a child is open.
ALTER TABLE ticket ADD COLUMN parent TEXT;

INSERT OR REPLACE INTO reportfmt(rn,owner,title,mtime,cols,sqlcode,jx) VALUES(
  7, 'todd', 'Requirements and their children', now(), 'type/status/what',
  'SELECT p.tkt_uuid AS UUID, datetime(p.tkt_mtime) AS Modified,
          p.title AS What, p.type, p.status,
          (SELECT count(*) FROM ticket c WHERE c.parent = p.tkt_uuid) AS children,
          (SELECT count(*) FROM ticket c WHERE c.parent = p.tkt_uuid
             AND c.status NOT IN (''done'',''wontfix'')) AS unfinished
     FROM ticket p
    WHERE p.type = ''requirement''
    ORDER BY unfinished DESC, p.tkt_mtime DESC', '{}');

INSERT OR REPLACE INTO reportfmt(rn,owner,title,mtime,cols,sqlcode,jx) VALUES(
  8, 'todd', 'Unfinished work under a requirement', now(), 'status/what',
  'SELECT c.tkt_uuid AS UUID, datetime(c.tkt_mtime) AS Modified,
          c.title AS What, c.status, c.subsystem,
          (SELECT substr(t.title,1,40) FROM ticket t
             WHERE t.tkt_uuid LIKE c.parent || ''%'' LIMIT 1) AS parent,
          (SELECT substr(t.status,1,12) FROM ticket t
             WHERE t.tkt_uuid LIKE c.parent || ''%'' LIMIT 1) AS parent_status
     FROM ticket c
    WHERE c.parent IS NOT NULL AND c.parent <> ''''
      AND c.status NOT IN (''done'',''wontfix'')
    ORDER BY c.tkt_mtime', '{}');

