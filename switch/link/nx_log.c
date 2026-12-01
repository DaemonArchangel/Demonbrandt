#include <stdio.h>
#include <stdarg.h>
void nx_log(const char* fmt,...){va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);fflush(stderr);}
