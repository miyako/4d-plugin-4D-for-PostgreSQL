//%attributes = {"invisible":true}
#DECLARE() : Integer
// Opens the live test connection described by Resources/pgsql-test-conninfo.txt
// (a libpq connection string or URI, not committed). Returns 0 when the file
// is absent, so CI without a server runs the offline tests only. When the
// file exists, a failed connection is a test failure.
var $file : 4D.File
var $conninfo : Text
var $conn : Integer

$file:=Folder(fk resources folder).file("pgsql-test-conninfo.txt")
If (Not($file.exists))
	return 0
End if

$conninfo:=$file.getText()
$conninfo:=Replace string($conninfo; Char(Carriage return); "")
$conninfo:=Replace string($conninfo; Char(Line feed); "")
// The database parameter is expanded by libpq when it is a connection string.
$conn:=PGSQL_Connect(""; ""; ""; ""; $conninfo; ""; "")
ASSERT($conn#0; PGSQL_GetLastConnError(0))
return $conn
