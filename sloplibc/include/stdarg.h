#ifndef SLOP_STDARG_H
#define SLOP_STDARG_H

/*
 * Variable arguments. The calling convention is the compiler's business (x86_64 SysV
 * register save area), so these map onto the compiler builtins; no runtime code is
 * involved.
 */
typedef __builtin_va_list va_list;

#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_end(ap) __builtin_va_end(ap)
#define va_copy(dest, src) __builtin_va_copy(dest, src)

#endif
