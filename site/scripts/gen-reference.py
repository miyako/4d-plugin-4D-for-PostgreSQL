#!/usr/bin/env python3
"""Generate the command reference pages under src/content/docs/reference/.

Inputs:
  postgresql/manifest.json     command order (selector order) — via the repo checkout
  COMPATIBILITY.md             registered signatures and behavior notes (synced doc)
  site/reference/commands.json parameter names, directions and descriptions extracted
                               once from the 2004 *4D for PostgreSQL* reference guide
                               (references/4D_for_PostgreSQL_2004.pdf, not committed)

Output: site/src/content/docs/reference/<group>.mdx — committed documentation,
regenerate after COMPATIBILITY.md signature/behavior changes:

    python3 site/scripts/gen-reference.py
    PGSQL_REPO=/path/to/checkout python3 site/scripts/gen-reference.py
"""

import json
import os
import re
import sys
from pathlib import Path

site = Path(__file__).resolve().parent.parent
repo = Path(os.environ.get("PGSQL_REPO") or site.parent)

TYPE_NAMES = {"T": "Text", "L": "Longint", "O": "Blob", "Y": "Array"}
# PDF types -> 4D v21 types, for commands missing from the compatibility matrix.
PDF_TYPES = {"String": "Text", "Text": "Text", "Integer": "Longint",
             "Longint": "Longint", "Real": "Real", "Date": "Date",
             "Blob": "Blob", "Array": "Array"}

GROUPS = [
    ("connection", "Connection", "connect, close, reset and inspect connections"),
    ("execution", "Execution", "run SQL and read result status"),
    ("metadata", "Result metadata", "fields, rows, types and NULL flags"),
    ("values", "Typed values", "read field values as 4D types"),
    ("bytea", "Bytea and OID", "binary data and object identifiers"),
    ("large-objects", "Large Objects", "create, import, export and remove large objects"),
    ("bulk", "Bulk retrieval", "PGSQL_GetValues into arrays"),
    ("registration", "Registration", "PGSQL_Register"),
]

GROUP_OF = {}
for group, _, _ in GROUPS:
    for name in {
        "connection": ["PGSQL_Connect", "PGSQL_Close", "PGSQL_ResetConn", "PGSQL_GetDbName",
                       "PGSQL_GetUserName", "PGSQL_GetPassword", "PGSQL_GetHostname",
                       "PGSQL_GetPortNum", "PGSQL_GetOptions", "PGSQL_GetConnStatus",
                       "PGSQL_GetLastConnError"],
        "execution": ["PGSQL_Execute", "PGSQL_ExecuteWithBlob", "PGSQL_CloseResult",
                      "PGSQL_GetAffectedRows", "PGSQL_GetLastCmdStatus",
                      "PGSQL_GetResultStatus", "PGSQL_GetResultErrorMess"],
        "metadata": ["PGSQL_GetFieldCount", "PGSQL_GetFieldName", "PGSQL_GetRowCount",
                     "PGSQL_GetFieldIndex", "PGSQL_GetFieldType", "PGSQL_GetFieldMod",
                     "PGSQL_GetFieldSize", "PGSQL_IsBinaryTuples", "PGSQL_IsFieldDataNull",
                     "PGSQL_GetFieldLength"],
        "values": ["PGSQL_GetStringValue", "PGSQL_GetIntegerValue", "PGSQL_GetLongintValue",
                   "PGSQL_GetRealValue", "PGSQL_GetDateValue", "PGSQL_GetTimeValue",
                   "PGSQL_GetTextValue", "PGSQL_GetBooleanValue"],
        "bytea": ["PGSQL_GetOIDValue", "PGSQL_GetByteaValue", "PGSQL_EscapeBytea",
                  "PGSQL_UnescapeBytea"],
        "large-objects": ["PGSQL_CreateLOB", "PGSQL_ImportLOB", "PGSQL_ExportLOB",
                          "PGSQL_GetLOBData", "PGSQL_SetLOBData", "PGSQL_RemoveLOB"],
        "bulk": ["PGSQL_GetValues"],
        "registration": ["PGSQL_Register"],
    }[group]:
        GROUP_OF[name] = group

# Extra prose appended to a group's page, after the per-command entries.
GROUP_NOTES = {
    "connection": """
## Connecting

`PGSQL_Connect` maps its seven parameters onto libpq's `PQconnectdbParams`:
`database` may be a full connection string (`host=… sslmode=verify-full`) or a
`postgresql://` URI, and its settings are applied first, then overridden by the
non-empty separate parameters. Empty parameters fall back to the environment,
the service file and the password file. `client_encoding` is always `UTF8`,
`connect_timeout` defaults to 30 seconds, and a failed connect returns 0 with
the diagnostic read per calling process by `PGSQL_GetLastConnError(0)`. See
[SECURITY.md](../../docs/security/) for TLS.

`PGSQL_GetPassword` is disabled in default builds and returns
`PGSQL_ERR_UNSUPPORTED`; see the
[compatibility matrix](../../docs/compatibility/#ambiguity-register).
""",
    "execution": """
## Result status names

`PGSQL_GetResultStatus` reports one of the eight names of the 2004 guide —
`PGRES_EMPTY_QUERY`, `PGRES_COMMAND_OK`, `PGRES_TUPLES_OK`, `PGRES_COPY_OUT`,
`PGRES_COPY_IN`, `PGRES_BAD_RESPONSE`, `PGRES_NONFATAL_ERROR`,
`PGRES_FATAL_ERROR` — or, for statuses added by later libpq versions, libpq's
own `PGRES_*` name (`PGRES_UNKNOWN_STATUS` otherwise). An SQL error is a normal
result with status `PGRES_FATAL_ERROR`, not a 0 return.

**COPY.** `COPY … TO STDOUT` and `COPY … FROM STDIN` return `PGRES_COPY_OUT` /
`PGRES_COPY_IN`, but there is no command to transfer COPY data: COPY OUT data is
read and discarded, COPY IN is aborted, and the connection stays usable. Use
`COPY … TO/FROM 'file'`, `INSERT`, or Large Objects instead.
""",
    "values": """
## Reading values

All typed getters take `(resID; rowIndex; fieldIndex; value)` with zero-based
indexes. SQL NULL returns `PGSQL_ERR_NULL_VALUE` with the empty output — check
`PGSQL_IsFieldDataNull` when the distinction matters. Dates need ISO output
(PostgreSQL's default `DateStyle`); set `options=-c datestyle=ISO` otherwise.
Years are 1…9999 and fractional seconds are truncated. Text parsing always uses
the C locale. Binary-format results (binary cursors) decode natively for the
common types; anything else returns `PGSQL_ERR_CONVERSION` — use a text cursor
or a cast.
""",
    "bytea": """
## Order and format notes

`PGSQL_GetOIDValue` and `PGSQL_GetByteaValue` keep the legacy parameter order
**field before row**: `(resID; fieldIndex; rowIndex; value)` — the opposite of
the typed getters. OIDs are unsigned 32-bit values passed bit-for-bit: above
2³¹−1 they appear as negative Longints and are accepted back unchanged.

`PGSQL_EscapeBytea` always produces the hex format `\\x…` for standard
(`'…'`) literals — deterministic, unlike the legacy plug-in. See
[COMPATIBILITY.md](../../docs/compatibility/#bytea-and-oid) for the full
rationale.
""",
    "large-objects": """
## Transactions

Large Object descriptors are only valid inside a transaction. When the
connection is idle, each command runs in its own transaction (`BEGIN`, the
operation, `COMMIT`/`ROLLBACK`). Inside a transaction you opened with
`PGSQL_Execute($c; "BEGIN")`, commands never commit or roll back — your work is
never committed behind your back. Import and export run on the **client**
machine. Data moves in 256 KiB chunks with 64-bit offsets. See
[COMPATIBILITY.md](../../docs/compatibility/#large-object-transactions).
""",
    "bulk": """
## PGSQL_GetValues semantics

`startRow` ≥ 0 is the first row; `rowCount` ≤ 0 means "all remaining rows".
On success the array is resized to exactly the rows transferred and both
parameters report what happened. A `startRow` past the end is not an error
(`rowCount` = 0). On failure the array is left untouched, `startRow` becomes
−1 — there is no function result, as in the guide. SQL NULL becomes the
element type's empty value; use `PGSQL_IsFieldDataNull` when that matters.
Supported arrays: Integer, Longint, Real, Date, Text/String, Boolean.
""",
    "registration": """
`PGSQL_Register` always returns 0: there is no demo mode and no serial
validation. `PGSQL_REGISTER_INVALID` (10999) remains defined for code that
tests the legacy value but is never returned.
""",
}

# ---------------------------------------------------------------------------
# Parse COMPATIBILITY.md command matrix: name -> (signature tokens, return, behavior)

compat = (repo / "COMPATIBILITY.md").read_text()
matrix = {}
# Rows look like: | `PGSQL_X` | `(name:T; name2:L←) : L` | behavior |  — the return
# type is inside the same code span; void commands have no ` : X` suffix.
for m in re.finditer(r"\| `(PGSQL_\w+)` \| `([^`]+)` \| ([^|]+)\|", compat):
    name, cell, behavior = m.group(1), m.group(2).strip(), m.group(3).strip()
    ret = None
    rm = re.search(r"\)\s*:\s*(\w+)\s*$", cell)
    if rm:
        ret = rm.group(1)
        cell = cell[: rm.start() + 1]
    inner = cell.strip()[1:-1] if cell.startswith("(") else cell
    tokens = []
    for tok in inner.split(";"):
        tok = tok.strip()
        if not tok:
            continue
        tm = re.match(r"^(\w+):([TLOY]):?([←↔]?)$", tok)
        if tm:
            tokens.append({"name": tm.group(1), "type": tm.group(2), "dir": tm.group(3)})
    matrix[name] = {"tokens": tokens, "ret": ret, "behavior": behavior}

# PDF extract: name -> params (name, dir, desc), description
pdf = {e["name"]: e for e in json.loads((site / "reference/commands.json").read_text())}

manifest = json.loads((repo / "postgresql/manifest.json").read_text())
order = [re.match(r"(PGSQL_\w+)", c["syntax"]).group(1) for c in manifest["commands"]]


def esc(s):
    return s.replace("|", "\\|")


def render_command(name):
    e = pdf[name]
    info = matrix.get(name)
    tokens = info["tokens"] if info else []
    pdf_params = e["params"]
    if len(tokens) != len(pdf_params):
        print(f"warning: {name}: {len(tokens)} compat tokens vs {len(pdf_params)} pdf params", file=sys.stderr)

    parts = []
    for i, p in enumerate(pdf_params):
        tok = tokens[i] if i < len(tokens) else {}
        typ = TYPE_NAMES.get(tok.get("type", ""), PDF_TYPES.get(p["type"], p["type"]))
        direction = p["dir"] or tok.get("dir", "")
        suffix = {"→": "", "←": "←", "↔": "↔"}.get(direction, "")
        parts.append(f"{p['name']}: {typ}{suffix}")
    sig_params = "; ".join(parts) if parts else ""
    ret = info["ret"] if info else (e["return"] or "")
    ret_name = TYPE_NAMES.get(ret, ret or "")
    signature = f"`{name}({sig_params})" + (f" : {ret_name}" if ret_name else "") + "`"

    lines = [f"### `{name}`", "", signature, ""]
    if pdf_params:
        lines += ["| Parameter | Type | Description |", "|---|---|---|"]
        for i, p in enumerate(pdf_params):
            tok = tokens[i] if i < len(tokens) else {}
            typ = TYPE_NAMES.get(tok.get("type", ""), PDF_TYPES.get(p["type"], p["type"]))
            direction = p["dir"] or tok.get("dir", "")
            arrow = {"→": "→", "←": "←", "↔": "↔"}.get(direction, "")
            desc = esc(p["desc"])
            if arrow:
                desc = f"{arrow} {desc}"
            lines.append(f"| `{p['name']}` | {typ} | {desc} |")
        lines.append("")
    if e["result"] and e["result"].get("desc"):
        lines.append(f"**Returns:** {esc(e['result']['desc'])}")
        lines.append("")
    if e["description"]:
        lines.append(esc(e["description"]))
        lines.append("")
    if info and info["behavior"]:
        lines.append(f"**In this implementation:** {esc(info['behavior'])}")
        lines.append("")
    return "\n".join(lines)


outdir = site / "src/content/docs/reference"
outdir.mkdir(parents=True, exist_ok=True)

for group, title, blurb in GROUPS:
    names = [n for n in order if GROUP_OF.get(n) == group]
    fm = (
        "---\n"
        f'title: "Command reference: {title}"\n'
        f'description: "{blurb} — signatures, parameters and behavior of the PGSQL_* commands in this group."\n'
        "sidebar:\n"
        f"  order: {GROUPS.index((group, title, blurb)) + 1}\n"
        "editUrl: false\n"
        "---\n\n"
    )
    body = (
        f"The {len(names)} command{'s' if len(names) != 1 else ''} of the *{title}* group, in manifest order. "
        "Parameter descriptions come from the 2004 reference guide; signatures and "
        "behavior notes reflect this implementation — see "
        "[COMPATIBILITY.md](../../docs/compatibility/) for decisions and pinned tests.\n\n"
    )
    body += "\n".join(render_command(n) for n in names)
    body += GROUP_NOTES.get(group, "")
    (outdir / f"{group}.mdx").write_text(fm + body)
    print(f"reference/{group}.mdx: {len(names)} commands")
