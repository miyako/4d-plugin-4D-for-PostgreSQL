//%attributes = {"invisible":true}
// Unknown connection and result IDs fail with documented codes and
// leave outputs at their empty value (no host or server needed).
var $bad : Integer
var $t : Text
var $l : Integer
var $r : Real
var $d : Date
var $b : Blob

$bad:=987654

ASSERT(PGSQL_GetConnStatus($bad)=PGSQL_CONNECTION_BAD)
ASSERT(PGSQL_GetLastConnError($bad)="invalid connection ID")

$t:="sentinel"
ASSERT(PGSQL_GetDbName($bad; $t)=PGSQL_ERR_INVALID_CONNECTION)
ASSERT($t="")
$t:="sentinel"
ASSERT(PGSQL_GetHostname($bad; $t)=PGSQL_ERR_INVALID_CONNECTION)
ASSERT($t="")
$l:=7
ASSERT(PGSQL_GetPortNum($bad; $l)=PGSQL_ERR_INVALID_CONNECTION)
ASSERT($l=0)

// Handle-returning commands return 0 on failure.
ASSERT(PGSQL_Execute($bad; "SELECT 1")=0)
ASSERT(PGSQL_CreateLOB($bad; PGSQL_LOB_READ_WRITE)=0)

// Close of an unknown ID is a no-op.
PGSQL_Close($bad)
PGSQL_ResetConn($bad)
PGSQL_CloseResult($bad)

$t:="sentinel"
ASSERT(PGSQL_GetResultStatus($bad; $t)=PGSQL_ERR_INVALID_RESULT)
ASSERT($t="")
$l:=7
ASSERT(PGSQL_GetRowCount($bad; $l)=PGSQL_ERR_INVALID_RESULT)
ASSERT($l=0)
$r:=1.5
ASSERT(PGSQL_GetRealValue($bad; 0; 0; $r)=PGSQL_ERR_INVALID_RESULT)
ASSERT($r=0)
$d:=Current date
ASSERT(PGSQL_GetDateValue($bad; 0; 0; $d)=PGSQL_ERR_INVALID_RESULT)
ASSERT($d=!00-00-00!)
SET BLOB SIZE($b; 3; 0x0041)
ASSERT(PGSQL_GetByteaValue($bad; 0; 0; $b)=PGSQL_ERR_INVALID_RESULT)
ASSERT(BLOB size($b)=0)
SET BLOB SIZE($b; 3; 0x0041)
ASSERT(PGSQL_GetLOBData($bad; 1; $b)=PGSQL_ERR_INVALID_CONNECTION)
ASSERT(BLOB size($b)=0)

ARRAY LONGINT($values; 2)
var $start; $count : Integer
$start:=0
$count:=10
PGSQL_GetValues($bad; 0; $values; $start; $count)
ASSERT($start=-1)
ASSERT($count=0)
ASSERT(Size of array($values)=2)  // untouched on failure
