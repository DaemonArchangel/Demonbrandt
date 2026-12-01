// Diagnostic logger: one formatting/write critical section, no concurrent
// stdio stream writes in the adapted scheduler/worker/channel sources.
#include <stdio.h>
#include <stdarg.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <stddef.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned errors;
int nx_scheduler_log(const char* fmt,...)
{
    char buf[4096];
    pthread_mutex_lock(&lock);
    va_list ap;va_start(ap,fmt);
    int n=vsnprintf(buf,sizeof buf,fmt,ap);
    va_end(ap);
    int ok=n>=0&&(size_t)n<sizeof buf;
    if(ok){
        int fd=fileno(stderr);
        size_t at=0;
        while(at<(size_t)n){
            ssize_t rc=write(fd,buf+at,(size_t)n-at);
            if(rc<0&&errno==EINTR)continue;
            if(rc<=0){ok=0;break;}
            at+=(size_t)rc;
        }
    }
    if(!ok)++errors;
    pthread_mutex_unlock(&lock);
    return ok?n:-1;
}
int nx_scheduler_flush(void)
{
    pthread_mutex_lock(&lock);
    int rc=fflush(stderr);
    if(rc)++errors;
    pthread_mutex_unlock(&lock);
    return rc;
}
unsigned nx_scheduler_log_failures(void)
{
    pthread_mutex_lock(&lock);
    unsigned n=errors;
    pthread_mutex_unlock(&lock);
    return n;
}
