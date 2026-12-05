//%attributes = {"invisible":true}
// Live checks against a real server; skipped when no conninfo file exists
// (see test_live_connection).
var $conn; $res; $l; $oid; $oid2; $start; $count : Integer
var $t; $path : Text
var $r : Real
var $d : Date
var $in; $out : Blob

$conn:=test_live_connection
If ($conn=0)
	return
End if

ASSERT(PGSQL_GetConnStatus($conn)=PGSQL_CONNECTION_OK)
$t:=""
ASSERT(PGSQL_GetDbName($conn; $t)=PGSQL_OK)
ASSERT($t#"")

// ---- typed values (row, field order)
$res:=PGSQL_Execute($conn; "SELECT 42::int4 AS n, 'Grüße 日本語 😀'::text AS s, NULL::int4 AS z, "+\
"'2024-02-29'::date AS d, 1.5::float8 AS r, true AS b, '\\x00ff27'::bytea AS y FROM generate_series(1,3)")
ASSERT($res#0; PGSQL_GetLastConnError($conn))
$t:=""
ASSERT(PGSQL_GetResultStatus($res; $t)=PGSQL_OK)
ASSERT($t="PGRES_TUPLES_OK")
ASSERT(PGSQL_GetRowCount($res; $l)=PGSQL_OK)
ASSERT($l=3)
ASSERT(PGSQL_GetFieldCount($res; $l)=PGSQL_OK)
ASSERT($l=7)
ASSERT(PGSQL_GetFieldName($res; 1; $t)=PGSQL_OK)
ASSERT($t="s")
ASSERT(PGSQL_GetFieldIndex($res; "d"; $l)=PGSQL_OK)
ASSERT($l=3)

ASSERT(PGSQL_GetLongintValue($res; 2; 0; $l)=PGSQL_OK)
ASSERT($l=42)
ASSERT(PGSQL_GetTextValue($res; 0; 1; $t)=PGSQL_OK)
ASSERT(Compare strings($t; "Grüße 日本語 😀"; sk char codes)=0)
ASSERT(Length($t)=12)  // the emoji is a surrogate pair in 4D text
$l:=7
ASSERT(PGSQL_GetLongintValue($res; 0; 2; $l)=PGSQL_ERR_NULL_VALUE)
ASSERT($l=0)
ASSERT(PGSQL_IsFieldDataNull($res; 0; 2; $l)=PGSQL_OK)
ASSERT($l=1)
ASSERT(PGSQL_GetDateValue($res; 0; 3; $d)=PGSQL_OK)
ASSERT($d=!2024-02-29!)
ASSERT(PGSQL_GetRealValue($res; 0; 4; $r)=PGSQL_OK)
ASSERT($r=1.5)
ASSERT(PGSQL_GetBooleanValue($res; 0; 5; $l)=PGSQL_OK)
ASSERT($l=1)
// GetByteaValue keeps the legacy (field, row) order.
ASSERT(PGSQL_GetByteaValue($res; 6; 0; $out)=PGSQL_OK)
ASSERT(BLOB size($out)=3)
ASSERT($out{0}=0)
ASSERT($out{1}=255)
ASSERT($out{2}=39)
ASSERT(PGSQL_GetLongintValue($res; 3; 0; $l)=PGSQL_ERR_INVALID_ROW)
ASSERT(PGSQL_GetLongintValue($res; 0; 7; $l)=PGSQL_ERR_INVALID_FIELD)

// ---- bulk transfer
ARRAY LONGINT($ints; 0)
$start:=1
$count:=0  // all remaining rows
PGSQL_GetValues($res; 0; $ints; $start; $count)
ASSERT($start=1)
ASSERT($count=2)
ASSERT(Size of array($ints)=2)
ASSERT($ints{2}=42)
ARRAY TEXT($texts; 0)
$start:=0
$count:=10
PGSQL_GetValues($res; 1; $texts; $start; $count)
ASSERT($count=3)
ASSERT(Compare strings($texts{3}; "Grüße 日本語 😀"; sk char codes)=0)
PGSQL_CloseResult($res)
ASSERT(PGSQL_GetRowCount($res; $l)=PGSQL_ERR_INVALID_RESULT)

// ---- SQL errors still produce a result
$res:=PGSQL_Execute($conn; "SELECT * FROM pgsql_no_such_table")
ASSERT($res#0)
ASSERT(PGSQL_GetResultStatus($res; $t)=PGSQL_OK)
ASSERT($t="PGRES_FATAL_ERROR")
ASSERT(PGSQL_GetResultErrorMess($res; $t)=PGSQL_OK)
ASSERT($t#"")
PGSQL_CloseResult($res)

// ---- Large Objects (the plug-in wraps each call in its own transaction)
$oid:=PGSQL_CreateLOB($conn; PGSQL_LOB_READ_WRITE)
ASSERT($oid#0; PGSQL_GetLastConnError($conn))
SET BLOB SIZE($in; 300000; 0x00AB)
$in{0}:=0
ASSERT(PGSQL_SetLOBData($conn; $oid; $in)=PGSQL_OK)
ASSERT(PGSQL_GetLOBData($conn; $oid; $out)=PGSQL_OK)
ASSERT(BLOB size($out)=300000)
ASSERT($out{0}=0)
ASSERT($out{299999}=0x00AB)

$path:=Temporary folder+"pgsql-test-lob-日本.bin"
ASSERT(PGSQL_ExportLOB($conn; $path; $oid)=PGSQL_OK)
ASSERT(Test path name($path)=Is a document)
$oid2:=0
ASSERT(PGSQL_ImportLOB($conn; $path; $oid2)=PGSQL_OK)
ASSERT($oid2#0)
ASSERT(PGSQL_GetLOBData($conn; $oid2; $out)=PGSQL_OK)
ASSERT(BLOB size($out)=300000)
DELETE DOCUMENT($path)

ASSERT(PGSQL_RemoveLOB($conn; $oid)=PGSQL_OK)
ASSERT(PGSQL_RemoveLOB($conn; $oid2)=PGSQL_OK)
ASSERT(PGSQL_GetLOBData($conn; $oid; $out)=PGSQL_ERR_LARGE_OBJECT)
ASSERT(BLOB size($out)=0)

// ---- close invalidates the connection
PGSQL_Close($conn)
ASSERT(PGSQL_GetConnStatus($conn)=PGSQL_CONNECTION_BAD)
