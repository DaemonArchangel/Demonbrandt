#pragma once
// A mod's music in an open format (mods_sound.cpp, docs/184 stage 4a): sound/<bank>/<entry>.wav (or .flac, .ogg,
// .opus) plays in place of that entry of sound/<bank>.mowb, through a stand-in the runtime's ATRAC decoder reads the
// file for (ps3recomp cellAtrac.c).
#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ui::mods_sound {

// The derived banks' folder: DES_MODS_MUSIC_DIR, else <data folder>\mod_sound; empty when nothing is kept.
std::filesystem::path folder();

// For the mods in use (mods::in_use): the banks with stand-ins written again, then PS3_VFS_MODS with their folder
// first. Nothing with DES_MODS_MUSIC=0.
void run();

// One bank (bankFile) with stand-ins for these entries (entry -> the file, and its path below USRDIR with '/'),
// written to `out`. The count of stand-ins made; a line for each track into `lines` (what it is, or why not).
std::size_t make_bank(const std::filesystem::path& bankFile,
                      const std::map<unsigned, std::pair<std::filesystem::path, std::string>>& tracks,
                      const std::filesystem::path& out, std::vector<std::string>& lines);

}  // namespace ui::mods_sound
