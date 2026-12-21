# An assignment to `.` moves the location counter in GNU as; slopas has no such assignment
	.data
l:	.long	1
. = .+8
	.set	., 8
	.equ	., 8
.=.+8
 .  =	. + 8 # with spaces
	.set . , .+8
	.equ	.,.
. = .
. = 8; .byte 5
x: . = l+8
1: .=.-4
. = l
. =
. = undefined
	.globl	.
	.set	., 16
.:	.byte	5
. = .+4
