//%attributes = {"invisible":true}
If (Application info.headless)
	
	test_register
	test_invalid_handles
	test_connect_failure
	test_bytea
	test_live
	
	LOG EVENT(Into system standard outputs; "PASS"+Char(Line feed); Information message)
	
End if
