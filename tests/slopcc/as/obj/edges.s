# Edges that mutation testing showed untested (README §11): the short jump range at both
# ends, unary minus of a label difference not known yet, and octal escapes of at most
# three digits
	.text
1:	.skip	126, 0x90
	jmp	1b		# -128: short
2:	.skip	127, 0x90
	jmp	2b		# -129: near
3:	.skip	126, 0x90
	je	3b		# -128: short
	jmp	4f		# 127: short
	.skip	127, 0x90
4:	jmp	5f		# 128: near
	.skip	128, 0x90
5:	ret
	.data
b:	.quad	-(b - c)	# c is not defined yet: 24
	.quad	-(b - c) + 1
	.zero	8
c:	.ascii	"\1234"	# "S" (octal 123) then "4"
	.ascii	"\0\101\0000"
