# Control bytes from the input are written as \xNN in diagnostics (as slopld does).
	.byte 1 "[31mRED"
	.ascii "a" 
	.byte 1 "x"
