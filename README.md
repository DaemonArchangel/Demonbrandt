# Soulbrandt

> **Demonbrandt / Nintendo Switch experimental fork:** [Current developer handoff](HANDOFF.md) · [Engineering log](DEVELOPMENT.md) · [Switch testing instructions](switch/README.md). No playable Switch release yet.

Demonbrandt is an ARM64/Horizon porting experiment based on [Soulbrandt](https://github.com/JonathanDC64/Soulbrandt). The inherited desktop build, setup and release metadata retain the upstream product name. For the desktop player's workflow see [player setup](docs/52-player-setup.md); for developer prerequisites and the full build see [setup](docs/03-setup.md). The Switch workflow is separate and currently builds original synthetic diagnostics only.

## Desktop developer reference — BLUS30443 1.00

Use your own prepared, decrypted game executable at `work/game/EBOOT.ELF`, and the ps3recomp checkout pinned by `ps3recomp.pin`. From the repository root, the PPU generation commands for this supported executable are:

```sh
python ps3recomp/tools/ppu_loader.py work/game/EBOOT.ELF -o work/loader
python ps3recomp/tools/ppu_lifter.py work/game/EBOOT.ELF \
  --functions work/loader/EBOOT.functions.json --hle-stubs work/loader/EBOOT.imports.json \
  --override-funcs "0x167AC88=ds_malloc,0x167AC58=ds_free,0x273D38=des_move_post,0x724E40=des_menu_tick" \
  --insn-hooks @port/insn_hooks.txt --shadow-stack --chunk-lines 150000 --output work/recomp -j 16
python ps3recomp/tools/gen_hle_nids.py --all --out work/recomp/hle_nid_table.cpp
python scripts/apply_boot_patches.py work/recomp
```

The flags are shared with `scripts/lift_ppu.json`; update both together. Use `python scripts/build_spu.py --eboot work/game/EBOOT.ELF` for the SPU programs. These are inherited desktop commands, not a complete Switch game build. The proposed local Switch setup is documented in [switch/LOCAL_SETUP.md](switch/LOCAL_SETUP.md). Do not upload game executables, generated game code, firmware, or keys to this repository or CI.

## Upstream credit

The original PC recompilation and its documentation are the work of the Soulbrandt and ps3recomp contributors. See [upstream README](https://github.com/JonathanDC64/Soulbrandt#readme) for the desktop project.
