# Local labels: GNU as leaves names that begin with .L or two dots out of the symbol
# table (including `..` and `...`); an ordinary local label is written, and a two-dot
# label made global explicitly is written.
	.data
local:
	.byte	1
..two:
	.byte	2
..:
	.byte	3
...:
	.byte	4
	.globl	..global
..global:
	.byte	5
	.quad	local, ..two, ..global
	.globl	..ext
	.quad	..ext
	.weak	..weak
	.quad	..weak
