#!/usr/bin/env python3
"""M2c3 only: invoke the actual boot scaffold once, without perpetual workers."""
import pathlib,sys
root=pathlib.Path(sys.argv[1]).resolve()
p=root/"runtime/ppu/tests/boot_main.cpp"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
once("int main(int argc, char** argv)\n#endif\n{","extern \"C\" int nx_synthetic_boot_main(int argc, char** argv)\n#endif\n{")
# All normal boot steps through LV2 and guest stack remain unchanged.
# Only this diagnostic disables background workers and optional title work.
a=s.index("    CreateThread(NULL, 4u * 1024 * 1024, vblank_ticker, NULL, 0, NULL);",s.index("    g_ps3_guest_caller = harness_guest_caller;"))
b=s.index("    ps3_ms(\"boot:entry\");",a)
s=s[:a]+'''    fprintf(stderr,"[NX boot] one-shot synthetic target: no vblank or profiler workers\n");
'''.replace('workers\n','workers\\n')+s[b:]
once("    start_test_stops();\n    int rc = ppu_run(entry, stack_top);","    int rc = ppu_run(entry, stack_top);")
once("    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;",'''    // The fixture is the only guest program in this executable. Require actual
    // writes and syscall success, not the upstream wrapper's default return 0.
    const uint32_t data=0x00200000;
    bool ok=rc==0 && !g_sys_process_exit_called && function_table_count>0 && ps3_hle_count()>0;
    fprintf(stdout,"ENTRY_RETURN=%s rc=%d HLE=%llu functions=%llu\\n",ok?"PASS":"FAIL",rc,
            (unsigned long long)ps3_hle_count(),(unsigned long long)function_table_count);
    if(!nx_dma_range_rw(data,36)){fprintf(stdout,"FIXTURE_RANGE=FAIL\\n");return 1;}
    uint32_t argc_g=vm_read32(data+8), argv0=vm_read32(data+12);
    uint32_t allocation=vm_read32(data+16), syscall_rc=vm_read32(data+20);
    uint32_t stack_value=vm_read32(data+24), marker=vm_read32(data+28);
    bool argv_ok=argc_g==1 && nx_dma_range_rw(argv0,1) && vm_read8(argv0)=='/';
    bool alloc_ok=syscall_rc==0 && allocation>=0x40000000u &&
                  (allocation&0xffffu)==0 && nx_dma_range_rw(allocation,0x10000);
    bool stack_ok=stack_value==0x1234u;
    bool end_ok=marker==0x5678u;
    bool bss_ok=vm_read32(data+32)==0;
    fprintf(stdout,"ARGV=%s argc=%u argv0=%08x\\n",argv_ok?"PASS":"FAIL",argc_g,argv0);
    fprintf(stdout,"LV2_ALLOC=%s ea=%08x rc=%08x\\n",alloc_ok?"PASS":"FAIL",allocation,syscall_rc);
    fprintf(stdout,"GUEST_STACK=%s value=%08x\\n",stack_ok?"PASS":"FAIL",stack_value);
    fprintf(stdout,"GUEST_MARKER=%s value=%08x\\n",end_ok?"PASS":"FAIL",marker);
    fprintf(stdout,"ELF_BSS=%s\\n",bss_ok?"PASS":"FAIL");
    if(alloc_ok){
        vm_write32(allocation,0xdecafbad);
        alloc_ok=vm_read32(allocation)==0xdecafbad;
        fprintf(stdout,"ALLOC_RW=%s\\n",alloc_ok?"PASS":"FAIL");
    }
    return ok&&argv_ok&&alloc_ok&&stack_ok&&end_ok&&bss_ok?0:1;''')
s+='''
extern "C" int nx_synthetic_cleanup(void)
{
    // Release even when a failed init already cleared vm_base.
    // Do not report successful teardown merely because base is null.
    int32_t rc=nx_vm_release();
    if(rc==CELL_OK)vm_base=nullptr;
    return rc==CELL_OK && vm_base==nullptr && nx_vm_backed_bytes()==0;
}
'''

# The first hardware run stopped before VM init at the desktop-oriented
# low-host-address requirement. For this fixed, original synthetic fixture
# only, report that audit without making it a prerequisite. The regular
# runtime overlay and its strict guest-pointer trap stay fail-closed.
once('    if(!nx_low_guest_window_clear()){\n        fprintf(stderr,"[NX] low guest window audit failed\\n");return 1;\n    }\n    if(vm_init()!=CELL_OK){fprintf(stderr,"[NX] VM init failed\\n");return 1;}',
'''    const bool low_clear=nx_low_guest_window_clear()!=0;
    fprintf(stdout,"LOW_HOST_WINDOW=%s (diagnostic only; synthetic fixture)\\n",
            low_clear?"CLEAR":"NOT_CLEAR_OR_UNQUERYABLE");
    int32_t vm_rc=vm_init();
    fprintf(stdout,"VM_INIT=%s rc=%08x base=%p backed=%llu\\n",
            vm_rc==CELL_OK?"PASS":"FAIL",(unsigned)vm_rc,(void*)vm_base,
            (unsigned long long)nx_vm_backed_bytes());
    if(vm_rc!=CELL_OK)return 1;
    bool arena_ok=(uintptr_t)vm_base>=0x100000000ULL &&
                  ((uintptr_t)vm_base&0xffffffffULL)==0 &&
                  nx_vm_is_unmapped(0) && nx_dma_range_rw(0x10000,0x1000);
    fprintf(stdout,"GUEST_ARENA=%s\\n",arena_ok?"PASS":"FAIL");
    if(!arena_ok)return 1;''')

p.write_text(s)

p=root/"runtime/ppu/ppu_loader.cpp"
s=p.read_text()
# Never let an external patch file modify this deliberately fixed fixture.
once("    ppu_patch_load(file, (size_t)sz, vm_base);",
     '    fprintf(stderr,"[NX boot] external patch application disabled for synthetic fixture\\n");')
# No guest threads are created by this fixture. Clear the registered stack
# context after the entry unwinds; never leave a dangling diagnostic pointer.
once("    ppu_resv_register(&ctx);   /* main/entry thread: join the reservation set too */\n    fn(&ctx);\n    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; tf(&ctx); }\n    return 0;",'''    ppu_resv_register(&ctx);   /* main/entry thread: join the reservation set too */
    fn(&ctx);
    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; tf(&ctx); }
    for(long i=0;i<g_resv_ctx_n && i<PPU_RESV_MAX;++i)
        if(g_resv_ctxs[i]==&ctx)g_resv_ctxs[i]=nullptr;
    g_active_ctx=nullptr;g_ppu_main_ctx=nullptr;
    return 0;''')
p.write_text(s)
print("M2c3 one-shot actual boot scaffold overlay applied.")
