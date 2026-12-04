#!/usr/bin/env python3
"""M2c15: real worker reuse, controlled concurrent waits and idle drain.
Apply after taskset_async and taskset_lifetime overlays."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b,1)
p=root/"runtime/spu/spu_workload.c"
s=p.read_text()
s=once(s,"    if (!spu_async_pool_start(spu_async_run_one, j, 1)) {",
"""    extern int nx_async_pool_phase(void);
    if (!spu_async_pool_start(spu_async_run_one, j, !nx_async_pool_phase())) {""")
p.write_text(s)
p=root/"runtime/spu/spu_async_pool.c"
s=p.read_text()
# The original own-thread cases remain unchanged. Observe actual new-worker
# entry and reuse only in the subsequent pool phase.
s=once(s,"    spu_async_worker* w = (spu_async_worker*)p;\n    for (;;) {",
"""    spu_async_worker* w = (spu_async_worker*)p;
    extern void nx_async_pool_worker_started(void);
    nx_async_pool_worker_started();
    for (;;) {""")
s=once(s,"        w->fn = NULL;\n        fn(arg);",
"""        w->fn = NULL;
        if (!fn) break; /* explicit idle-drain sentinel */
        fn(arg);""")
s=once(s,"    if (w) { w->fn = fn; w->arg = arg; plat_event_set(&w->ev); return 1; }",
"""    if (w) {
        extern void nx_async_pool_worker_reused(void);
        nx_async_pool_worker_reused();
        w->fn = fn; w->arg = arg; plat_event_set(&w->ev);
        return 1;
    }""")
# Single submitting test thread invokes this only once every job is joined
# and all expected workers are on the idle list. Not a general pool shutdown
# API: callers must quiesce submission first. Signal under lock so a worker
# timing out cannot free an event while it is being signalled.
s += """
int nx_async_pool_drain_idle(void)
{
    plat_mutex_lock(&s_aw_lock);
    int n=0;
    while (s_aw_idle) {
        spu_async_worker* w=s_aw_idle;
        s_aw_idle=w->next;
        --s_aw_idle_n;
        w->fn=NULL;
        w->arg=NULL;
        plat_event_set(&w->ev);
        ++n;
    }
    plat_mutex_unlock(&s_aw_lock);
    return n;
}
"""
p.write_text(s)
# Respect detach-attribute failure; previous platform code ignored it.
p=root/"runtime/platform/plat_posix.c"
s=p.read_text()
s=once(s,"    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);\n    int rc = 0;",
"""    int rc=pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (rc) { pthread_attr_destroy(&attr); return 0; }""")
p.write_text(s)
print("M2c15 real pool reuse and quiescent idle drain overlay ready")
