//%attributes = {"invisible":true}
// Escape then unescape returns every byte value. The escaped form is a
// SQL string literal body, so a quote (39) is doubled and is excluded here.
var $in; $escaped; $out : Blob
var $i; $n : Integer

SET BLOB SIZE($in; 255)
$n:=0
For ($i; 0; 255)
	If ($i#39)
		$in{$n}:=$i
		$n:=$n+1
	End if
End for

PGSQL_EscapeBytea($in; $escaped)
ASSERT(BLOB size($escaped)>BLOB size($in))
PGSQL_UnescapeBytea($escaped; $out)
ASSERT(BLOB size($out)=255)
For ($i; 0; 254)
	ASSERT($out{$i}=$in{$i})
End for

// Empty input gives empty output.
SET BLOB SIZE($in; 0)
PGSQL_EscapeBytea($in; $escaped)
ASSERT(BLOB size($escaped)=0)
PGSQL_UnescapeBytea($in; $out)
ASSERT(BLOB size($out)=0)
