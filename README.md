# MelRoms Player

MelRoms Player is a desktop music player for browsing a local library, shaping playback with a configurable DSP chain, and bringing lyrics and visualizers into the listening experience. It also includes YouTube search, playback, recommendations, and downloads.

It's a personal project by me, [MelodyIV (MelRoms)](https://github.com/MelodyIV). I made it for people who want to make their player their own instead of being stuck with someone else's idea of how it should look and sound.

## Features

### Your music library

Pick a library folder and browse your music from the sidebar. The player scans supported files, reads available tags and artwork, and shows track information in the file list. Search can find local tracks and YouTube results; the player also supports a playback queue and previous/next controls.

Recognized extensions include MP3, FLAC, M4A, MP4, OGG, WAV, AIFF, WebM, AVI, MKV, MOV, and M4V. **Recognizing a file doesn't guarantee it will play:** support also depends on the file's actual codecs and the playback libraries.

#### How the default library is organized

By default, the **first folder under your chosen library folder** becomes the sidebar entry. Files below it are collected under that entry, including files in deeper subfolders. For example:

```text
Music/                         <- choose this as the library folder
├── Artist One/                <- sidebar entry: Artist One
│   ├── Album A/
│   │   ├── cover.jpg
│   │   └── Track 01.flac
│   └── Loose Track.mp3
└── Artist Two/                <- sidebar entry: Artist Two
    └── Song.mp3
```

The default grouping is based on **folder names**, not artist tags. Albums and other subfolders aren't separate expandable sidebar levels: their supported files appear together in their top-level folder's list. Files placed directly in the library root are grouped by their filename, so putting them inside a folder usually makes for a cleaner sidebar.

#### Change the organization

Open **File → Library** in Settings:

- Choose a primary library folder, and turn it on or off as a source.
- Add specific folders from elsewhere on your computer; remove them from the source list whenever you like.
- Exclude folders you don't want in the library, including their contents.
- Choose whether to scan subfolders.
- Choose how the sidebar groups tracks:
  - **Top:** first folder under each source—the original behavior.
  - **Source:** one entry per selected source folder.
  - **Folder:** group by the file's immediate parent folder.
  - **Tag:** group by embedded artist metadata.
  - **All:** put the scanned music into one entry.
- Use **Refresh library** after adding or changing files on disk.

These are grouping options, not changes to your folder structure: adding or removing a source doesn't move or delete the music. Overlapping sources are deduplicated; a more specific source takes priority when the same file is found in multiple sources. Folders with the same displayed group name are combined. The configured YouTube download folder is kept separate from normal source scanning.

#### Album covers

The player first looks for artwork embedded in the current file. If it can't find any, it looks for images alongside the file and in its parent folder. Recognized names include `cover`, `folder`, `album`, `albumart`, `art`, and `front` with common image extensions; an image named after the folder can also be used. It then tries an image named after the track, other images in the track folder, and finally embedded artwork from nearby tracks.

For the most predictable result, embed artwork in the file or place a `cover.jpg` or `cover.png` beside the tracks. If the player falls back to another image or track in the same folder, the artwork may not be the one you expected.

### Playback and DSP

Open **DSP** to build an audio processing chain. Add processors, adjust their parameters, change their order, bypass the chain, and save or load your settings. Available tools include:

- **31-band graphic EQ** and bass/treble tone controls.
- **Dynamics:** compressor, noise gate, limiter, peak normalization, and ReplayGain controls.
- **Effects:** reverb, echo/delay, soft clip/drive, bit crusher, and vocal remover.
- **Stereo and channels:** stereo widening, Meier crossfeed, balance, reverse channels, and rotation.
- **FxSound import:** map supported EQ values from an FxSound profile to the player's EQ. Other FxSound effects aren't reproduced as a complete profile.

**DSP limitations:** the options labelled PPHS and SSRC currently apply filtering rather than changing the audio stream's sample rate. The listed mono/stereo and multichannel conversion/downmix processors are currently placeholders, not working format converters. Don't rely on those options for sample-rate conversion or surround downmixing.

### YouTube tools

- Search YouTube and play results from inside the player.
- Open **Rec.** for recommendations related to the current YouTube playback. With autoplay enabled, recommendations can continue playback when the queue is empty.
- Open **Downloads** to download tracks or playlists. You can choose a download folder and configure a cookies file in Settings when needed.

YouTube features require an internet connection and rely on external services and tools, including **yt-dlp** and **FFmpeg**. Results and availability can change. A cookies file may contain sensitive account information—keep it private. Only download content you have permission to download.

### Lyrics

Display lyrics over the cover or video, or use a detached lyrics panel in a custom layout. Search for lyrics online, preview results, and edit them yourself. The editor supports line timestamps and individual word timestamps, with configurable keyboard shortcuts.

Plain lyrics, line-timed lyrics, and word-timed lyrics are saved separately as `.txt`, `.lrc`, and `.words.lrc`, respectively, in a `lyrics` folder next to the player. Saving another version of the **same type** can overwrite that type's existing file, so keep backups of work you don't want to lose.

The Lyrics settings include controls for alignment, font size, spacing, active-line scale, colors, opacity, fades, background, highlighting, glow, shadow, and animation. There's a live preview while you adjust them.

### Visualizers and appearance

The player includes multiple music-reactive visualizer styles. Change their sensitivity, opacity, frame-rate limit, scanlines, and cycling interval—or put the visualizer behind the file list. Visual effects depend on the audio and visualizer settings.

Customize interface colors, album art and video opacity, UI scaling, click volume, playback controls, seek and volume bars, and animations in Settings. Under **Appearance → Edit layout**, move and resize the main panels, toggle supported panels, and use snapping or reset the layout. The main panels are customizable; not every individual control is a separate movable panel.

## What it doesn't do

- It doesn't support every codec or guarantee playback of every file with a recognized extension.
- YouTube search, playback, recommendations, and downloads aren't guaranteed to work in every region or indefinitely; they depend on network access and changes to YouTube or its tools.
- It isn't a general-purpose streaming service, cloud library, or library-sync tool.
- The resampler-labelled and channel-conversion options have the limitations described above.
- It doesn't currently include an automatic updater.

## Getting started

1. Download a release from the **Releases** page and run the included installer or application.
2. Open **File → Library**, choose your music folder, and browse the sidebar. If your collection lives in multiple places, add more source folders there.
3. Open **DSP** to adjust your sound, or leave it alone and just listen.
4. Open **Rec.**, **Search**, or **Downloads** for the YouTube features. These need a working internet connection and the required external tools.
5. Explore **Appearance**, **Visualizer**, **Lyrics**, **Shortcuts**, and **Theme** in Settings to make the player yours.

Settings and the library cache are stored locally in your user profile. Lyrics are stored next to the player, and downloads go to the configured download folder.

## Screenshots

<img width="1200" height="820" alt="Player_5fM0mQUuW2" src="https://github.com/user-attachments/assets/aa53059f-bd84-4316-a018-4a91e1b095e2" />
<img width="1195" height="821" alt="image" src="https://github.com/user-attachments/assets/820a0376-51ab-4468-875b-e821a0a3b7b8" />

## Credits

Created by **MelodyIV (MelRoms)**.

Qwen 3.6 35B-A3B

> I personally use this daily and haven't had problems with file deletion or data corruption. This project is my baby, and there is no malicious code anywhere in this app. I just want to listen to music without ads.
>
> That said, software can have bugs, and I can't take responsibility for data loss. Please back up your music and lyrics, especially before editing or replacing files.
