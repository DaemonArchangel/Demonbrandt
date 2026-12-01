#!/usr/bin/env python3
"""Compile real asset-free monolithic runtime translation units independently.
Exit nonzero on ANY failure, but keep all logs and results. No link or NRO.
"""
import argparse, concurrent.futures, json, os, pathlib, re, shlex, subprocess, time
p=argparse.ArgumentParser()
p.add_argument("root",type=pathlib.Path)
p.add_argument("out",type=pathlib.Path)
p.add_argument("--jobs",type=int,default=2)
a=p.parse_args()
root=a.root.resolve();out=a.out.resolve();out.mkdir(parents=True,exist_ok=True)
repo=pathlib.Path(__file__).resolve().parents[2]
d=pathlib.Path(os.environ.get("DEVKITPRO","/opt/devkitpro"))
cc=d/"devkitA64/bin/aarch64-none-elf-gcc"
cxx=d/"devkitA64/bin/aarch64-none-elf-g++"
nm=d/"devkitA64/bin/aarch64-none-elf-nm"
common=["-march=armv8-a+crc+crypto","-mtune=cortex-a57","-mtp=soft","-fPIE",
        "-ffunction-sections","-fdata-sections","-O1","-D__SWITCH__","-D_GNU_SOURCE","-D_DEFAULT_SOURCE",
        "-DPPU_VM_NO_INLINE=1","-DPS3RECOMP_NO_DECRYPT","-Werror=attributes",
        "-fno-strict-aliasing","-ffp-contract=off"]
inc=[root,root/"include",root/"runtime/ppu",root/"runtime/spu",
     root/"third_party/mbedtls/include",repo/"switch/vm",repo/"switch/spu",repo/"switch/runtime",
     d/"libnx/include",d/"portlibs/switch/include"]
inc += [root/"libs"/x for x in ("system","filesystem","input","audio","video","network","spurs","sync","codec","font","misc")]
common += ["-I"+str(x) for x in inc]
sources=[
    "runtime/platform/win32_compat.c","runtime/platform/plat_posix.c",
    "runtime/ppu/ppu_loader.cpp","runtime/ppu/ppu_hle.cpp","runtime/ppu/ppu_fs.cpp",
    "runtime/ppu/ppu_sysprx.cpp","runtime/ppu/tests/boot_main.cpp",
    "runtime/memory/vm_local.c","runtime/memory/vm_sysmem.c",
    "runtime/syscalls/sys_memory.c","runtime/syscalls/sys_vm.c",
    "runtime/spu/spu_channels.c","runtime/spu/spu_coherency.c",
    "runtime/spu/spu_dispatch_mt.c","runtime/spu/spu_lifted_thread.c",
    "runtime/spu/spu_raw.c","runtime/spu/spu_interp.c","runtime/spu/spu_async_pool.c",
    "runtime/spu/spurs_job.c","runtime/spu/spurs_policy.c","runtime/spu/spurs_task.c",
    "libs/spurs/cellSpurs.c","libs/spurs/spurs_runtime.c","libs/spurs/spurs_taskset.c",
    "libs/spurs/spurs_queue.c","libs/spurs/spurs_lfqueue.c",
]
for src in sources:
    if not (root/src).is_file(): raise SystemExit("Missing pinned source: "+src)
def build(src):
    name=src.replace("/","__")
    obj=out/(name+".o");log=out/(name+".log")
    cpp=src.endswith(".cpp")
    cmd=[str(cxx if cpp else cc),*common, "-std=gnu++23" if cpp else "-std=gnu11"]
    if not cpp:cmd += ["-Werror=implicit-function-declaration"]
    cmd += ["-c",str(root/src),"-o",str(obj)]
    start=time.monotonic()
    try:
        proc=subprocess.run(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors="replace",timeout=180)
        rc=proc.returncode;body=proc.stdout
    except subprocess.TimeoutExpired as e:
        rc=124;body=(e.stdout or b"").decode(errors="replace") if isinstance(e.stdout,bytes) else e.stdout or ""
        body+="\nCOMPILER TIMEOUT\n"
    status="PASS" if rc==0 and obj.is_file() else "FAIL"
    if status=="PASS":
        symbols=subprocess.run([str(nm),"-u",str(obj)],capture_output=True,text=True,errors="replace")
        (out/(name+".undefined.txt")).write_text(symbols.stdout+symbols.stderr)
    log.write_text(shlex.join(cmd)+"\n"+body)
    first=next((x.strip() for x in body.splitlines() if re.search(r"(fatal error|error):",x)), "")
    return {"source":src,"status":status,"returncode":rc,"seconds":round(time.monotonic()-start,2),"first_error":first,"log":log.name}
# Native bridge is compiled separately to preserve the 26-source comparison.
bridge=repo/"switch/runtime/nx_platform.c"
bridge_cmd=[str(cc),*common,"-std=gnu11","-Werror=implicit-function-declaration","-c",str(bridge),"-o",str(out/"nx_platform.o")]
bp=subprocess.run(bridge_cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors="replace",timeout=180)
(out/"nx_platform.log").write_text(shlex.join(bridge_cmd)+"\\n"+bp.stdout)
bridge_ok=bp.returncode==0 and (out/"nx_platform.o").is_file()
print("NX_PLATFORM_BRIDGE="+("PASS" if bridge_ok else "FAIL"),flush=True)
if not bridge_ok: print(bp.stdout,flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
    results=list(pool.map(build,sources))
passed=sum(x["status"]=="PASS" for x in results)
report={"pin":subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip(),
        "compiler":subprocess.check_output([str(cc),"--version"],text=True).splitlines()[0],
        "compiled":passed,"total":len(results),"nx_platform_bridge":"PASS" if bridge_ok else "FAIL","scope":"compile only; no link/boot or hardware acceptance",
        "results":results}
(out/"report.json").write_text(json.dumps(report,indent=2)+"\n")
lines=["# M2c1 runtime compile frontier","",
       f"{passed}/{len(results)} translation units compiled. No link or hardware test.",
       "Native platform bridge: "+("PASS" if bridge_ok else "FAIL"),"",
       "| Source | Status | First error |","|---|---|---|"]
for r in results:
    lines.append("| "+r["source"]+" | "+r["status"]+" | "+r["first_error"].replace("|","\\|").replace("\n"," ")+" |")
(out/"report.md").write_text("\n".join(lines)+"\n")
print("\n".join(lines),flush=True)
raise SystemExit(0 if passed==len(results) and bridge_ok else 1)
