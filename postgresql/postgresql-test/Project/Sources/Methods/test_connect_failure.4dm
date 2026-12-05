//%attributes = {"invisible":true}
// A refused connection returns 0; its message is kept for this process
// and read back with connection ID 0.
var $conn : Integer
$conn:=PGSQL_Connect("127.0.0.1"; "1"; ""; ""; "postgres"; "nobody"; "")
ASSERT($conn=0)
ASSERT(PGSQL_GetLastConnError(0)#"")
ASSERT(PGSQL_GetConnStatus($conn)=PGSQL_CONNECTION_BAD)
