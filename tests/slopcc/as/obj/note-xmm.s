# The XMM feature bit of .note.gnu.property comes from the instruction, not from an
# %xmm register operand (GNU as sets it for every SSE instruction).
	cvttsd2si (%rax), %eax
