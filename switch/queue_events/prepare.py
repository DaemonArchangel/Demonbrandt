#!/usr/bin/env python3
"""Diagnostic-only receive barrier and event observation on the pinned runtime."""
import pathlib,subprocess,sys
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b,1)
p=root/"runtime/syscalls/sys_event.c"
s=p.read_text()
start=s.index("int64_t sys_event_queue_receive(ppu_context* ctx)")
end=s.index("int64_t sys_event_queue_tryreceive(",start)
fn=s[start:end]
fn=once(fn,"            int rc = pthread_cond_timedwait(&q->not_empty, &q->lock, &ts);",
"""            extern void nx_event_wait_enter(uint32_t);
            nx_event_wait_enter(queue_id);
            int rc = pthread_cond_timedwait(&q->not_empty, &q->lock, &ts);""")
p.write_text(s[:start]+fn+s[end:])
p=root/"runtime/spu/spu_lifted_thread.c"
s=p.read_text()
s=once(s,"    spu_run_with_halt(spu_indirect_branch, ctx);",
"""    extern void nx_event_peer_gate(void);
    nx_event_peer_gate();
    spu_run_with_halt(spu_indirect_branch, ctx);""")
p.write_text(s)
p=root/"libs/spurs/spurs_queue.c"
s=p.read_text()
s=once(s,"    if (rc != 0x8001000Bu) return rc;                  /* woken, or the queue is gone */",
"""    if (rc == 0) {
        extern void nx_event_received(uint32_t, const ppu_context*);
        nx_event_received(eq, &c);
    }
    // Diagnostic only: a missing notification must fail, not silently recheck.
    if (rc == 0x8001000Bu) {
        fprintf(stderr,"EVENT_RECEIVE_TIMEOUT eq=%u\n",eq);
        return rc;
    }
    if (rc != 0x8001000Bu) return rc;                  /* woken, or the queue is gone */""".replace('eq=%u\n','eq=%u\\n'))
p.write_text(s)
print("M2c9 timed receive observation, worker gate and fail-on-timeout overlay applied.")
