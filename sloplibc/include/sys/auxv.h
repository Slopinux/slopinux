#ifndef SLOP_SYS_AUXV_H
#define SLOP_SYS_AUXV_H

#define AT_PHDR   3UL
#define AT_PHENT  4UL
#define AT_PHNUM  5UL
#define AT_PAGESZ 6UL
#define AT_MINSIGSTKSZ 51UL

/* A missing key returns zero and sets errno to ENOENT. */
unsigned long getauxval(unsigned long key);

#endif
