# A name that looks like a section's but names no section of the file is an ordinary
# symbol (undefined, global), as in GNU as; a section's name is refused (err/secname.s)
	.data
	.quad	.never
	.quad	.text.notasection+8
