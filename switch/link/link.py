#!/usr/bin/env python3
"""M2c2: strict executable link frontier, original synthetic lift only."""
import argparse, concurrent.futures, json, os, pathlib, re, shlex, struct, subprocess, sys
p=argparse.ArgumentParser()
p.add_argument("root",type=pathlib.Path)
p.add_argument("baseline",type=pathlib.Path)
p.add_argument("out",type=pathlib.Path)
p.add_argument("--jobs",type=int,default=2)
p.add_argument("--boot",action="store_true")
p.add_argument("--scheduler",action="store_true")
p.add_argument("--checked-hle",action="store_true")
p.add_argument("--spurs-queues",action="store_true")
p.add_argument("--queue-peer",action="store_true")
p.add_argument("--queue-events",action="store_true")
p.add_argument("--queue-contention",action="store_true")
p.add_argument("--taskset",action="store_true")
p.add_argument("--taskset-async",action="store_true")
p.add_argument("--taskset-lifetime",action="store_true")
p.add_argument("--taskset-pool",action="store_true")
p.add_argument("--taskset-parked",action="store_true")
p.add_argument("--taskset-ppu-wake",action="store_true")
p.add_argument("--taskset-ppu-lifted",action="store_true")
p.add_argument("--taskset-spu-wake",action="store_true")
p.add_argument("--compute",action="store_true")
p.add_argument("--compute-scale",action="store_true")
p.add_argument("--compute-mixed",action="store_true")
p.add_argument("--bulk",action="store_true")
a=p.parse_args()
if a.scheduler and not a.boot:p.error("--scheduler requires --boot")
if a.checked_hle and not a.boot:p.error("--checked-hle requires --boot")
if a.spurs_queues and not a.boot:p.error("--spurs-queues requires --boot")
if a.queue_peer and (not a.spurs_queues or a.scheduler):p.error("--queue-peer requires --spurs-queues and excludes --scheduler")
if a.queue_events and not a.queue_peer:p.error("--queue-events requires --queue-peer")
if a.queue_contention and not a.queue_peer:p.error("--queue-contention requires --queue-peer")
if a.taskset and (not a.boot or a.scheduler or a.queue_peer):p.error("--taskset requires --boot and excludes scheduler/queue peer images")
if a.taskset_async and (not a.boot or a.scheduler or a.queue_peer or a.taskset):p.error("--taskset-async requires --boot and excludes other lifted fixture modes")
if a.taskset_lifetime and not a.taskset_async:p.error("--taskset-lifetime requires --taskset-async")
if a.taskset_pool and not a.taskset_lifetime:p.error("--taskset-pool requires --taskset-lifetime")
if a.taskset_parked and not a.taskset_pool:p.error("--taskset-parked requires --taskset-pool")
if a.taskset_ppu_wake and not a.taskset_parked:p.error("--taskset-ppu-wake requires --taskset-parked")
if a.taskset_ppu_lifted and not a.taskset_ppu_wake:p.error("--taskset-ppu-lifted requires --taskset-ppu-wake")
if a.taskset_spu_wake and not a.taskset_ppu_lifted:p.error("--taskset-spu-wake requires --taskset-ppu-lifted")
if a.compute and not a.taskset_ppu_lifted:p.error("--compute requires --taskset-ppu-lifted")
if a.compute and a.taskset_spu_wake and not a.bulk:p.error("combined SPU wake and compute requires --bulk")
if a.compute_scale and not a.compute:p.error("--compute-scale requires --compute")
if a.compute_mixed and not a.compute_scale:p.error("--compute-mixed requires --compute-scale")
if a.bulk and (not a.compute_mixed or not a.taskset_spu_wake):p.error("--bulk requires --compute-mixed and --taskset-spu-wake")
root=a.root.resolve();base=a.baseline.resolve();out=a.out.resolve()
out.mkdir(parents=True,exist_ok=True)
repo=pathlib.Path(__file__).resolve().parents[2]
d=pathlib.Path(os.environ.get("DEVKITPRO","/opt/devkitpro"))
bin=d/"devkitA64/bin"
cc=bin/"aarch64-none-elf-gcc";cxx=bin/"aarch64-none-elf-g++";ar=bin/"aarch64-none-elf-ar";nm=bin/"aarch64-none-elf-nm"
pin="3b71de065cbc548e7356a7e685ded1249a70702a"
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()==pin
baseline=json.loads((base/"report.json").read_text())
assert baseline["pin"]==pin and baseline["compiled"]==baseline["total"]==26 and baseline["nx_platform_bridge"]=="PASS"
old={r["source"] for r in baseline["results"]}
base_objs=[base/(s.replace("/","__")+".o") for s in sorted(old)]+[base/"nx_platform.o"]
assert all(x.is_file() for x in base_objs)
common=["-march=armv8-a+crc+crypto","-mtune=cortex-a57","-mtp=soft","-fPIE",
        "-ffunction-sections","-fdata-sections","-O1","-D__SWITCH__","-D_GNU_SOURCE","-D_DEFAULT_SOURCE",
        "-DPPU_VM_NO_INLINE=1","-DPS3RECOMP_NO_DECRYPT","-Werror=attributes",
        "-fno-strict-aliasing","-ffp-contract=off"]
dirs=("system","filesystem","input","audio","video","network","spurs","sync","codec","font","misc","hardware")
inc=[root,root/"include",root/"runtime/ppu",root/"runtime/spu",root/"third_party/mbedtls/include",
     repo/"switch/vm",repo/"switch/spu",repo/"switch/runtime",repo/"switch/link",out/"generated",
     d/"libnx/include",d/"portlibs/switch/include"]
inc += [root/"libs"/x for x in dirs]
common += ["-I"+str(x) for x in inc]
if a.scheduler:common += ["-DNX_SCHEDULER_DIAGNOSTIC=1","-I"+str(root/"nx_generated/spu")]
if a.checked_hle:common += ["-DNX_CHECKED_HLE_DIAGNOSTIC=1"]
if a.spurs_queues:common += ["-DNX_SPURS_QUEUES_DIAGNOSTIC=1"]
if a.queue_peer:common += ["-DNX_QUEUE_PEER_DIAGNOSTIC=1","-I"+str(root/"nx_generated/spu")]
if a.queue_events:common += ["-DNX_QUEUE_EVENTS_DIAGNOSTIC=1"]
if a.queue_contention:common += ["-DNX_QUEUE_CONTENTION_DIAGNOSTIC=1"]
if a.taskset:common += ["-DNX_TASKSET_DIAGNOSTIC=1","-I"+str(root/"nx_generated/spu")]
if a.taskset_async:common += ["-DNX_TASKSET_ASYNC_DIAGNOSTIC=1","-I"+str(root/"nx_generated/spu")]
if a.taskset_lifetime:common += ["-DNX_TASKSET_LIFETIME_DIAGNOSTIC=1"]
if a.taskset_pool:common += ["-DNX_TASKSET_POOL_DIAGNOSTIC=1"]
if a.taskset_parked:common += ["-DNX_TASKSET_PARKED_DIAGNOSTIC=1"]
if a.taskset_ppu_wake:common += ["-DNX_TASKSET_PPU_WAKE_DIAGNOSTIC=1"]
if a.taskset_ppu_lifted:common += ["-DNX_TASKSET_PPU_LIFTED_DIAGNOSTIC=1"]
if a.taskset_spu_wake:common += ["-DNX_TASKSET_SPU_WAKE_DIAGNOSTIC=1"]
if a.compute:common += ["-DNX_COMPUTE_DIAGNOSTIC=1"]
if a.compute_scale:common += ["-DNX_COMPUTE_SCALE_DIAGNOSTIC=1"]
if a.compute_mixed:common += ["-DNX_COMPUTE_MIXED_DIAGNOSTIC=1"]
if a.bulk:
    build_sha=os.environ.get("GITHUB_SHA","local")
    assert build_sha=="local" or re.fullmatch(r"[0-9a-f]{40}",build_sha)
    common += ["-DNX_BULK_DIAGNOSTIC=1",'-DNX_BULK_BUILD_SHA="'+build_sha+'"']
# Match the upstream non-split, no-decrypt, no optional renderer/media/UPnP
# source collection. Platform-dependent failures are intentionally reported.
paths=set()
for folder in [*(root/"libs"/x for x in dirs),root/"runtime/diag"]:
    paths.update(folder.rglob("*.c"))
for suffix in ("*.c","*.cpp"):
    paths.update(x for x in (root/"runtime").rglob(suffix)
                 if not any(y in x.relative_to(root/"runtime").parts for y in ("tests","ppu","host")))
paths.update((root/"third_party/at3_standalone").glob("*.cpp"))
paths.update((root/"third_party/monocypher").glob("*.c"))
paths.update((root/"third_party/mbedtls/library").glob("*.c"))
paths.update(root/x for x in ("libs/video/rsx_shader_msl.cpp","libs/codec/sail_movie.cpp"))
paths={x for x in paths if "tests" not in x.relative_to(root).parts and
       x.name not in ("sceNpCommerce.c","edat_decrypt.c","rsx_vulkan_backend.c") and
       x.relative_to(root).as_posix() not in old}
# Original two-word PPC function, generated by the same pinned lifter.
# It is not a retail function, and this gate does not execute it.
gen=out/"generated";gen.mkdir(exist_ok=True)
raw=gen/"synthetic.ppc"
words=[0x38600000,0x4e800020]
if a.boot:
    # lis r5,0x20; save argc and argv[0]; allocate 64K through syscall 348;
    # save result; write/read main guest stack; completion marker; blr.
    words=[0x3ca00020,0x90650008,0x80c40004,0x90c5000c,0x38a50010,
           0x3c600001,0x38800200,0x3960015c,0x44000002,0x3ca00020,
           0x90650014,0x38c01234,0x90c1fff0,0x80e1fff0,0x90e50018,
           0x38c05678,0x90c5001c,0x4e800020]
funcs=[{"start":0x10000,"end":0x10000+4*len(words)}]
if a.taskset_ppu_lifted:
    # Original PPC64 leaves: r3=store EA, r4=new value, r5=load EA.
    # Use r6 for loaded value; real CR0.EQ and reservation reset are observed.
    # X-form opcode31, XO 20/84 for lwarx/ldarx and 150/214 for stwcx./stdcx.
    def x(rt,ra,rb,xo,rc=0):
        return (31<<26)|(rt<<21)|(ra<<16)|(rb<<11)|(xo<<1)|rc
    for ea,load,store in [(0x10080,20,150),(0x10090,84,214)]:
        assert 0x10000+len(words)*4<=ea
        words.extend([0x60000000]*((ea-0x10000)//4-len(words)))
        words.extend([x(6,0,5,load),x(4,0,3,store,1),0x4e800020])
        funcs.append({"start":ea,"end":ea+12})
if a.compute_mixed:
    # Original PPC64 arithmetic leaf: four unsigned 64-bit accumulators,
    # r8 loop count supplied by caller. No guest memory access or syscalls.
    ea=0x100a0
    assert 0x10000+len(words)*4<=ea
    words.extend([0x60000000]*((ea-0x10000)//4-len(words)))
    leaf=[x(4,4,5,266),x(5,5,4,316),x(6,6,7,266),x(7,7,6,316),
          0x3908ffff,0x2c080000,0x4082ffe8,0x4e800020]
    words.extend(leaf)
    funcs.append({"start":ea,"end":ea+4*len(leaf)})
code=struct.pack(">"+"I"*len(words),*words)
assert not a.boot or len(code)<=0x100
raw.write_bytes(code)
(gen/"functions.json").write_text(json.dumps(funcs))
if a.boot:
    image=bytearray(0x208);image[:7]=b"\x7fELF\x02\x02\x01"
    struct.pack_into(">HHIQQQIHHHHHH",image,16,2,21,1,0x200000,64,0,0,64,56,2,0,0,0)
    struct.pack_into(">IIQQQQQQ",image,64,1,5,0x100,0x10000,0x10000,len(code),0x1000,0x100)
    struct.pack_into(">IIQQQQQQ",image,120,1,6,0x200,0x200000,0x200000,8,0x1000,0x100)
    image[0x100:0x100+len(code)]=code
    struct.pack_into(">II",image,0x200,0x10000,0x200100)
    (gen/"boot_fixture.h").write_text("static const unsigned char boot_fixture[]={"+",".join(map(str,image))+"};\n")
def command(cmd,log,timeout=180):
    try:
        r=subprocess.run(list(map(str,cmd)),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors="replace",timeout=timeout)
        code=r.returncode;body=r.stdout
    except subprocess.TimeoutExpired as e:
        code=124;body=e.stdout or ""
        if isinstance(body,bytes):body=body.decode(errors="replace")
        body+="\nTIMEOUT\n"
    log.write_text(shlex.join(list(map(str,cmd)))+"\n"+body)
    return code,body
for name,cmd in [
    ("lift",[sys.executable,root/"tools/ppu_lifter.py",raw,"--raw","--base","0x10000","--code-end",hex(0x10000+len(code)),"--functions",gen/"functions.json","--jobs","1","--single-file","--source-name","ppu_recomp.cpp","--output",gen]),
    ("nids",[sys.executable,root/"tools/gen_hle_nids.py","--all","--out",gen/"hle_nid_table.cpp"])]:
    rc,body=command(cmd,out/(name+".log"))
    if rc:print(body,flush=True);raise SystemExit(rc)
if a.taskset_ppu_lifted:
    lifted=(gen/"ppu_recomp.cpp").read_text()
    for token in ("func_00010080", "func_00010090", "ppu_stwcx32(", "ppu_stdcx64(", "ctx->reserve_value", "ctx->crf[0]"):
        assert token in lifted,token
if a.compute_mixed:
    lifted=(gen/"ppu_recomp.cpp").read_text()
    for token in ("func_000100A0","ctx->gpr[4]","ctx->gpr[8]","ctx->crf[0]"):
        assert token in lifted,token
# Actual adapter and generated code are direct link inputs.
direct=[("nx_vm",repo/"switch/vm/nx_vm.cpp"),("nx_dma_range",repo/"switch/spu/dma_range.cpp"),
        ("generated_ppu",gen/"ppu_recomp.cpp"),("generated_hle",gen/"hle_nid_table.cpp"),
        ("nx_log",repo/"switch/link/nx_log.c"),
        ("nx_newlib",repo/"switch/link/nx_newlib.c"),
        ("nx_audio",repo/"switch/link/nx_audio.c"),("nx_fiber",repo/"switch/link/nx_fiber.c"),
        ("nx_fiber_swap",repo/"switch/link/nx_fiber_swap.S"),
        ("nx_pad",repo/"switch/link/nx_pad.c")]
if a.boot:direct.append(("nx_boot_entry",repo/"switch/boot/entry.c"))
if a.checked_hle:direct.append(("nx_checked_hle_test",repo/"switch/checked_hle/test.c"))
if a.spurs_queues:direct.append(("nx_spurs_queues_test",repo/"switch/spurs_queues/test.c"))
if a.taskset:direct.extend([("nx_taskset_test",repo/"switch/taskset/test.c"),("generated_spu",root/"nx_generated/spu/spu_recomp.c")])
if a.taskset_async:direct.extend([("nx_async_taskset_test",repo/"switch/taskset_async/test.c"),("generated_spu",root/"nx_generated/spu/spu_recomp.c"),("nx_scheduler_log",repo/"switch/scheduler/log.c")])
if a.compute:direct.append(("nx_compute_test",repo/"switch/compute/test.c"))
if a.queue_peer:direct.extend([("nx_queue_peer_test",repo/"switch/queue_peer/test.c"),("generated_spu",root/"nx_generated/spu/spu_recomp.c"),("nx_scheduler_log",repo/"switch/scheduler/log.c")])
if a.scheduler:direct.extend([("nx_scheduler_test",repo/"switch/scheduler/test.c"),("generated_spu",root/"nx_generated/spu/spu_recomp.c"),("nx_scheduler_log",repo/"switch/scheduler/log.c")])
items=[(x.relative_to(root).as_posix().replace("/","__"),x,False) for x in sorted(paths)]
items += [(n,x,True) for n,x in direct]
def build(item):
    name,src,is_direct=item
    obj=out/(name+".o");log=out/(name+".log")
    cpp=src.suffix==".cpp"
    cmd=[cxx if cpp else cc,*common,"-std=gnu++23" if cpp else "-std=gnu11"]
    if src.suffix==".S":cmd=[cc,*common]
    elif not cpp:cmd+=["-Werror=implicit-function-declaration"]
    rc,body=command([*cmd,"-c",src,"-o",obj],log)
    passed=rc==0 and obj.is_file()
    first=next((x.strip() for x in body.splitlines() if re.search(r"(fatal error|error):",x)),"")
    return {"source":str(src),"object":obj.name,"direct":is_direct,"status":"PASS" if passed else "FAIL","first_error":first,"log":log.name}
with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
    results=list(pool.map(build,items))
ok=[r for r in results if r["status"]=="PASS"]
failed=[r for r in results if r["status"]=="FAIL"]
archive=out/"libnx_runtime_frontier.a"
archive_objs=[out/r["object"] for r in ok if not r["direct"]]
arc_rc,_=command([ar,"rcs",archive,*archive_objs],out/"archive.log") if archive_objs else (1,"")
link_rc=1;body=""
# Always attempt a genuine strict link with the successful objects, even
# when other sources fail, so the linker provides an independent dependency
# inventory. The overall gate stays red if ANY required source failed.
if arc_rc==0:
    link_rc,body=command([cxx,"-specs="+str(d/"libnx/switch.specs"),
        "-march=armv8-a+crc+crypto","-mtune=cortex-a57","-mtp=soft","-fPIE",
        "-Wl,--gc-sections","-Wl,--no-undefined","-Wl,-Map="+str(out/"runtime.map"),
        "-L"+str(d/"libnx/lib"),"-L"+str(d/"portlibs/switch/lib"),
        "-o",out/"runtime.elf",*base_objs,*[out/r["object"] for r in ok if r["direct"]],
        "-Wl,--start-group",archive,"-lnx","-lc","-lm","-lstdc++","-pthread","-Wl,--end-group"],
        out/"link.log",180)
    if link_rc==0:
        command([nm,"-u",out/"runtime.elf"],out/"linked-undefined.log")
# A successful executable is still NOT a bootable release. Never package it.
unresolved=sorted(set(re.findall(r"undefined reference to [\x60']([^\x60'\n]+)'",body)))
report={"pin":pin,"baseline":26,"additional_total":len(results),"additional_compiled":len(ok),
        "archive_rc":arc_rc,"link_rc":link_rc,"undefined_symbols":unresolved,"results":results,
        "scope":"strict headless synthetic link only, no NRO or hardware execution"}
(out/"report.json").write_text(json.dumps(report,indent=2)+"\n")
lines=["# M2c2 strict runtime link frontier","",
       f"Baseline 26/26; additional {len(ok)}/{len(results)} compiled.",
       f"Archive rc={arc_rc}; strict executable link rc={link_rc}; unresolved names parsed={len(unresolved)}.",
       "No NRO or hardware execution.","","## Compile failures"]
lines += ["- "+r["source"].replace(str(root)+"/","")+": "+r["first_error"] for r in failed]
lines += ["","## Unresolved linker names"]+["- "+x for x in unresolved]
(out/"report.md").write_text("\n".join(lines)+"\n")
print("\n".join(lines),flush=True)
print("M2C2_LINK_RESULT="+("PASS" if not failed and arc_rc==0 and link_rc==0 else "FAIL"),flush=True)
raise SystemExit(0 if not failed and arc_rc==0 and link_rc==0 else 1)
