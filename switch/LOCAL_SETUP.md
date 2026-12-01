# Demonbrandt NX — local game preparation design

Status: design only, 2026-12-01. No retail NRO exists. Keep all game-derived material off GitHub and public CI.

## First supported target for testing

BLUS30443 US disc v1.00 is the reference address set in scripts/lift_ppu.json. The inherited tools/setup/des_setup/game_table.json recognizes additional regional/digital releases; none is established on NX. Begin with a legally obtained, extracted PS3_GAME directory, PARAM.SFO, original files and locally prepared EBOOT.elf (PPC64 big endian). The existing desktop setup can use RPCS3 on the PC to prepare required files or accept already prepared inputs. Required SDAT preparation varies by title. Optional libsre.prx is accepted by desktop setup; its NX requirement is unestablished. Do not transfer keys or firmware by default.

## Proposed workflow

1. Reuse local gamefiles.py validation and the stage/lift portions of tools/setup/des_setup. No upload. Keep intermediates under ignored work/ or a separate user data directory.
2. Use pinned ppu_loader.py, ppu_lifter.py with existing title overrides, imports and hooks; scripts/build_spu.py and pinned spu_lifter.py for SPU images/jobs. Preserve checks; title-specific glue still needs porting.
3. Cross-compile on PC with devkitA64/libnx and appropriate verified Clang support if required; link monolithic native ELF with game-derived objects, runtime and eventually NX Vulkan HAL/presentation. elf2nro creates the local executable. Desktop host/DLL split and setup compiler cannot be reused unchanged.
4. Copy original game tree and needed prepared files alongside the NRO. Proposed SD layout, not an implemented contract:

    sdmc:/switch/Demonbrandt/Demonbrandt.nro
    sdmc:/switch/Demonbrandt/game/PS3_GAME/PARAM.SFO
    sdmc:/switch/Demonbrandt/game/PS3_GAME/USRDIR/...
    sdmc:/switch/Demonbrandt/game/PS3_GAME/USRDIR/EBOOT.elf
    sdmc:/switch/Demonbrandt/gamedata/ (saves)
    sdmc:/switch/Demonbrandt/cache/ (local caches)
    sdmc:/switch/Demonbrandt/logs/ (diagnostics)

Preserve original game data and avoid host absolute paths or symlinks on FAT32; verify individual file size limits before copying. Proposed VFS maps /dev_bdvd to game/ and /dev_hdd0 to gamedata/dev_hdd0; actual path mapping and prepared SDAT layout must be implemented and validated. A local installer should check free space and hash/size before copying. Do not require recompilation on Switch, Switchroot, or overclocking. Launch via full-memory title takeover. Offline first.

No raw game/firmware data, keys, lifted retail code, game-linked NRO, or retail shader cache in public CI/repo. Respect licenses including the eventual Mesa combined-work source obligations. The current public diagnostic builds remain entirely asset-free. This is not an install instruction for a playable build yet.
