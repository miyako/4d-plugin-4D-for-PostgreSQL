//%attributes = {"invisible":true}
// PGSQL_EscapeBytea always produces the hex format ("\x" + hex digits),
// whatever connections exist, and PGSQL_UnescapeBytea restores every byte.
var $in; $escaped; $out : Blob
var $i : Integer
var $hex : Text

SET BLOB SIZE($in; 256)
For ($i; 0; 255)
	$in{$i}:=$i
End for

PGSQL_EscapeBytea($in; $escaped)
ASSERT(BLOB size($escaped)=(2+(2*256)))
$hex:=BLOB to text($escaped; UTF8 text without length)
// "=" on Text ignores case; compare character codes to pin lowercase digits.
ASSERT(Compare strings(Substring($hex; 1; 8); "\\x000102"; sk char codes)=0)
ASSERT(Compare strings(Substring($hex; 509); "fdfeff"; sk char codes)=0)
PGSQL_UnescapeBytea($escaped; $out)
ASSERT(BLOB size($out)=256)
For ($i; 0; 255)
	ASSERT($out{$i}=$i)
End for

// Empty input: the empty bytea literal "\x", which unescapes to nothing.
SET BLOB SIZE($in; 0)
PGSQL_EscapeBytea($in; $escaped)
ASSERT(BLOB to text($escaped; UTF8 text without length)="\\x")
PGSQL_UnescapeBytea($escaped; $out)
ASSERT(BLOB size($out)=0)
