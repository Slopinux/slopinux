# A label or a .set with a section's name is refused, also when the section comes
# later in the file (GNU as refuses such a label too)
	.text
.text:
	nop
.later:
	nop
	.set	.data, 1
	.section .later,"a"
