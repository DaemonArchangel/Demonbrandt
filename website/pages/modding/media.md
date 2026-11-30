# Music, movies and textures

The PC version reads some kinds of files the PS3 can't, so these need no converting.

## Music

The game's music is in banks (`sound/<bank>.mowb`, one track per entry from 1 up). Put a track in an open format
beside where the bank would be:

```
sound/ds_bgm_m01/1.wav      plays in place of the bank ds_bgm_m01's first track
sound/ds_bgm_m01/1.loop     optional: the loop
```

- **Formats:** WAV (16, 24 or 32-bit PCM, or 32-bit float; 8 to 384 kHz; mono to 8 channels, the first two played),
  FLAC, Ogg Vorbis and Opus.
- **The loop file** holds one line: `none`, or `<start> <end>` in the file's own samples, the end included. Without
  one, the track loops whole if the game's track looped.
- The file is resampled to the track's rate (48 kHz for the game's music).
- A file that can't play gets no stand-in: the game's own track plays, and the log says why.

## Movies

Put `movie/<name>.webm` beside where the game's `movie/<name>.pam` would be, for example `movie/ds_title.webm` for
the one behind the title menu.

- **Formats:** WebM with VP9 or VP8 pictures and Opus or Vorbis sound. No H.264, AAC or MP4.
- **Size:** any. Each picture is scaled to 1280x720.
- **Sound** is made 48 kHz stereo. A file with no sound plays silence with its pictures.
- **On Linux,** the name is the game's movie's name in its case, with `.webm` in lowercase.
- When the file can't be played, the game's movie plays, and the log says why.

## Textures bigger than the disc's

Textures can be any size. At each start, a mod's texture bigger than the disc's texture of the same name goes to the
game at the disc's size, and the renderer draws the mod's full texture in its place. So big textures don't use up
the game's video memory or its file loader.

- This covers DXT1, DXT3 and DXT5 textures (not cube maps) in a `.tpf`, or in an archive of them: equipment pieces,
  characters, objects, cutscenes and effects.
- It keeps a second copy of each texture it covers in the data folder (`mod_textures`), so a big texture mod takes
  about twice its own size on the disk.
- It needs the current renderer: the older one (on Linux, Renderer D3D12) loads mods' textures whole, as before.
