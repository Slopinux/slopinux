# GNU as reads up to three decimal digits after a backslash as octal digits, so 8 and 9
# give other bytes than they seem to ("\18" is 0x10, "\189" 0x89); slopas refuses them
	.ascii	"\08"
	.ascii	"\18"
	.ascii	"\189"
	.ascii	"\778"
	.ascii	"\8"
	.ascii	"a\0999"
