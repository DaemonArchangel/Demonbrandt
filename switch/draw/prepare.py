#!/usr/bin/env python3
"""Reuse pinned headless HAL; extract unchanged layout and pipeline helpers."""
import pathlib,subprocess,sys
root=pathlib.Path(sys.argv[1]).resolve()
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"hal/prepare.py"),str(root)])
s=(root/"libs/video/tests/test_gpu_vk.c").read_text()
def fn(name,next_anchor):
    begin=s.index(name)
    end=s.index(next_anchor,begin)
    return s[begin:end]
# Only the layout and pipeline configuration helpers; fixture/acceptance
# remain explicit NX harness code with checked handles and bounded waits.
parts=[
    fn("static gpu_layout_slot slot(", "static gpu_static_sampler clamp_sampler("),
    fn("static gpu_layout guest_layout(", "/* Today's blit root signature"),
    fn("static void draw_desc(", "/* What a draw binds"),
]
(root/"libs/video/tests/nx_draw_helpers.inc").write_text("\n".join(parts))
