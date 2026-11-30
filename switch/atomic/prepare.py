#!/usr/bin/env python3
"""Build-only source-derived atomic core. Full channel scheduler is not linked."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"spu/prepare.py"),str(root)])
s=(root/"runtime/spu/spu_channels.c").read_text()
start=s.index("static inline int spu_getllar_read(")
end=s.index("/* GETLLAR idle-poll back-off",start)
helper=s[start:end]
# Source-derived locked transaction statements, excluding diagnostics and title
# callbacks. Verify exact anchors from the pinned implementation.
begin=s.index("    case MFC_PUTLLC_CMD:",s.index("static int spu_mfc_atomic("))
end=s.index("    case MFC_PUTLLUC_CMD:",begin)
conditional=s[begin:end]
unconditional=s[end:s.index("    default:",end)]
condition="""if (ctx->resv_valid && ctx->resv_ea == ea &&
            memcmp(mem, ctx->resv_line, MFC_ATOMIC_LINE) == 0)"""
copy="memcpy(mem, ls, MFC_ATOMIC_LINE);"
for snippet in (condition,copy,"spu_coh_notify_write(ea);","ctx->atomic_stat = 0;","ctx->atomic_stat = 1;","ctx->resv_valid = 0;"):
    assert snippet in conditional,snippet
for snippet in (copy,"spu_coh_notify_write(ea);","ctx->resv_valid = 0; ctx->atomic_stat = 2;"):
    assert snippet in unconditional,snippet
# Extract exact helper; the bounded wrapper reproduces the checked locked
# branch only. No upstream no-op fast path, diagnostics, PPU hooks or scheduler.
out=root/"nx_generated/spu"
(out/"nx_atomic_core.inc").write_text(helper+'''
static int nx_atomic_command(spu_context* ctx,uint32_t cmd)
{
    if(cmd!=MFC_GETLLAR_CMD && cmd!=MFC_PUTLLC_CMD && cmd!=MFC_PUTLLUC_CMD)return 0;
    uint32_t ea=ctx->mfc_eal,lsa=ctx->mfc_lsa;
    // Explicit NX test policy: reject high EA, misalignment, LS overflow and unmapped lines.
    if(ctx->mfc_eah || (ea&127u) || (lsa&127u) || lsa>SPU_LS_SIZE-MFC_ATOMIC_LINE ||
       !mfc_ea_range_committed(ea,MFC_ATOMIC_LINE)){
        ctx->resv_valid=0;
        ctx->atomic_stat=1;
        return 0;
    }
    uint8_t* ls=ctx->ls+lsa;
    uint8_t* mem=vm_base+ea;
    if(cmd==MFC_GETLLAR_CMD){
        if(!spu_getllar_read(ctx,ea,ls,mem))
            spu_lockline_unlock_ea(ea,MFC_ATOMIC_LINE);
        return 1;
    }
    spu_lockline_lock_ea(ea,MFC_ATOMIC_LINE);
    if(cmd==MFC_PUTLLC_CMD){
        '''+condition+''' {
            '''+copy+'''
            ctx->resv_valid=0;
            spu_coh_notify_write(ea);
            ctx->atomic_stat=0;
        } else {
            ctx->atomic_stat=1;
        }
        ctx->resv_valid=0;
    } else {
        '''+copy+'''
        spu_coh_notify_write(ea);
        ctx->resv_valid=0; ctx->atomic_stat=2;
    }
    spu_lockline_unlock_ea(ea,MFC_ATOMIC_LINE);
    return 1;
}
''')
print("Extracted pinned GETLLAR helper and generated bounded locked atomic test core.")
