#!/usr/bin/env python3
"""M2c14 isolated queued-job accounting and join error propagation.
Run after taskset_async/prepare.py. No title images or production changes.
"""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b,1)
p=root/"runtime/spu/spu_workload.c"
s=p.read_text()
# The scheduler can dispatch a child while already holding ts_lock. Preserve
# that lock order; only take it if the current caller does not hold it.
s=once(s,"static void ts_lock(void)   { while (InterlockedExchange(&s_ts_lock, 1)) Sleep(0); }\nstatic void ts_unlock(void) { InterlockedExchange(&s_ts_lock, 0); }",
"""static _Thread_local int nx_ts_owned;
static void ts_lock(void) {
    while (InterlockedExchange(&s_ts_lock, 1)) Sleep(0);
    nx_ts_owned=1;
}
static void ts_unlock(void) {
    nx_ts_owned=0;
    InterlockedExchange(&s_ts_lock, 0);
}""")
s=once(s,"static void spu_taskset_job_begin(uint32_t taskset_ea, uint32_t taskid)",
"""/* Account at submission, under the same lock as generation and join.
 * live now includes accepted jobs not yet started or not yet cleaned up. */
static int nx_taskset_job_reserve(uint32_t ea, LONG* gen) {
    *gen=0;
    if (!ea) return 1;
    int held=nx_ts_owned;
    if (!held) ts_lock();
    int i=ts_life_idx(ea);
    if (i>=0) {
        *gen=s_ts_life[i].gen;
        ++s_ts_life[i].live;
    }
    if (!held) ts_unlock();
    return i>=0;
}
static void nx_taskset_job_rollback(uint32_t ea) {
    if (!ea) return;
    int held=nx_ts_owned;
    if (!held) ts_lock();
    int i=ts_life_idx(ea);
    if (i<0 || s_ts_life[i].live<=0) abort();
    --s_ts_life[i].live;
    if (!held) ts_unlock();
}
static void spu_taskset_job_begin(uint32_t taskset_ea, uint32_t taskid)""")
s=once(s,"t_job_gen = s_ts_life[i].gen; s_ts_life[i].live++;",
          "t_job_gen = s_ts_life[i].gen; /* already counted at submission */")
s=once(s,"j->gen = spu_taskset_gen_peek(j->taskset_ea);",
          "if (!nx_taskset_job_reserve(j->taskset_ea, &j->gen)) { free(j); return 0; }")
s=once(s,"if (!spu_async_pool_start(spu_async_run_one, j, 1)) { free(j); return 0; }",
"""if (!spu_async_pool_start(spu_async_run_one, j, 1)) {
        nx_taskset_job_rollback(j->taskset_ea);
        free(j);
        return 0;
    }""")
s=once(s,"    spu_taskset_job_begin(j->taskset_ea, j->taskid);",
"""    extern void nx_async_before_start(uint32_t,uint32_t);
    nx_async_before_start(j->taskset_ea,j->taskid);
    spu_taskset_job_begin(j->taskset_ea, j->taskid);""")
# Every return from async_run flows through async_run_one. Retain accounting
# until all guest accesses and stack-range cleanup finish, even stale jobs.
old="spu_taskset_job_end(j->taskset_ea, j->taskid);"
assert s.count(old)==3,s.count(old)
s=s.replace(old,"/* lifetime released in async_run_one */")
s=once(s,"    spu_async_run((spu_async_job*)p);",
"""    spu_async_job* j=(spu_async_job*)p;
    uint32_t ea=j->taskset_ea, id=j->taskid;
    spu_async_run(j);""")
s=once(s,"        spu_mfc_forget_range(lo, hi);\n    }\n}\n\nint spu_workload_dispatch_job",
"""        spu_mfc_forget_range(lo, hi);
    }
    spu_taskset_job_end(ea,id);
}

int spu_workload_dispatch_job""")
# Restore the child's pending state on a failed submit, so it is not silently
# lost. The caller already owns ts_lock and marks run before dispatch.
s=once(s,"    spu_workload_dispatch_async(vm_base + elf, (uint32_t)sz, ctx);",
"""    if (!spu_workload_dispatch_async(vm_base + elf, (uint32_t)sz, ctx)) {
        run[t / 8] &= (uint8_t)~m;
        spurs_bitset_set(taskset_ea + CSTS_PENDING_READY, t);
    }""")
p.write_text(s)
p=root/"runtime/spu/spu_async_pool.c"
s=p.read_text()
s=once(s,"int spu_async_pool_start(spu_async_pool_fn fn, void* arg, int own_thread)\n{",
"""int spu_async_pool_start(spu_async_pool_fn fn, void* arg, int own_thread)
{
    extern int nx_async_reject_launch(void);
    if (nx_async_reject_launch()) return 0; /* deterministic test injection */""")
p.write_text(s)
p=root/"libs/spurs/cellSpurs.c"
s=p.read_text()
# Short timeout in this diagnostic only. Use explicit non-success when jobs
# remain; exact retail SDK error semantics still need independent audit.
s=once(s,"int live = spu_taskset_join(taskset_ea, 20000);",
          "int live = spu_taskset_join(taskset_ea, 25);")
s=once(s,'live ? " -- tasks still running after 20s" : "");\n    return CELL_OK;',
          'live ? " -- jobs still outstanding after diagnostic deadline" : "");\n    return live ? CELL_SPURS_TASK_ERROR_BUSY : CELL_OK;')
p.write_text(s)
print("M2c14 queued accounting, launch rollback, teardown and bounded join overlay ready")
