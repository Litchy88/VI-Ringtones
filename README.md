# 📱 VI Ringtones — v1.1.2

[![Discord](https://img.shields.io/badge/Discord-Join%20our%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/y5n4WAd8M)

**Your own ringtones in GTA VI: one for Jason, one for Lucia, and your own text message sound. Powered by VODKA and VISE.**

VI Ringtones adds a new line to the in-game phone's ringtone menu. Pick it, and your MP3 rings instead of the game's ringtone. The sound is mixed into the game's own audio, with no separate player running next to it.

## ✨ Features

### 🎵 Custom Ringtones

- A different MP3 for Jason and for Lucia.
- Selected from the in-game phone, like any other ringtone.
- Preview in the menu, just like the original ringtones.
- Your choice is remembered for each character.
- The 10 original ringtones stay available.

### 💬 Custom Text Message Sound

- Your own MP3 when a text message arrives.
- Separate volume, and can be turned off.

### 🎮 DualSense Speaker

- With VODKA 0.9.2 or newer, your sounds also play on the controller's speaker, like the game's own ringtones.
- **Can't hear the game's own ringtones in your headset anymore?** By default, VODKA 0.9.2 plays phone sounds on the controller only. In game, press **F10**, open the controller settings and set **Controller speaker** to both outputs.

### 🔊 Automatic Volume

- Quiet and loud MP3 files are brought to a similar level.
- Silence at the start of a file is skipped, so it plays right away.

### 🔁 Silent Ringtone Workaround

- During testing, the game's own ringtones sometimes went silent after many quick changes in the menu, even without this mod.
- VI Ringtones notices it and replays the ringtone, if the game already played it since launch.
- These sounds are only kept in memory, never saved to disk.

## 📋 Requirements

| Component | Version |
|---|---|
| Operating system | Windows x64 |
| GTA VI | build 1.0.2.1 only |
| VODKA | tested in game with 0.9.2 |
| VISE | tested in game with 0.9.7 |

On another game build, the mod stays inactive and says so in `vise.log`.

**No music is included.** Use your own MP3 files.

## 📥 Installation

1. Download `VI-Ringtones-1.1.2.zip` from the [Releases](https://github.com/Litchy88/VI-Ringtones/releases) section.
2. Close the game and VODKA completely.
3. Extract the archive and copy the `plugins` folder into your main VODKA directory, next to `vodka.exe`.
4. Put your MP3 files in `plugins/VI_Ringtones/Audio`, with these exact names:

| File | Used for | Length used |
|---|---|---|
| `Jason.mp3` | Jason's ringtone | first 60 seconds |
| `Lucia.mp3` | Lucia's ringtone | first 60 seconds |
| `Notification.mp3` | Text messages, both characters | first 5 seconds |

Every file is optional. If one ringtone is missing, the other one is used for both characters. Without `Notification.mp3`, the game keeps its own sound.

## 📞 How to Use

1. Launch the game and open the phone.
2. Go to **Settings**, then **Ringtone**.
3. Scroll to the last line, **« Sonnerie personnalisée »** ("custom ringtone"), and select it.
4. Do the same with the other character.

The line's name is in French in every game language for now.

| Shortcut | Action |
|---|---|
| Numpad 9 | Turn the custom ringtone on / off for the current character |

## ⚙️ Settings

Edit `plugins/VI_Ringtones/config.ini` while the game is closed:

| Setting | Effect |
|---|---|
| `Volume` | Ringtone volume, 0 to 100 |
| `NotificationVolume` | Text message volume, 0 to 100 |
| `CustomNotifications` | `0` keeps the game's text message sound |

The mod also saves each character's choice in this file.

Both volumes can also be changed in game from [Atlas Menu](https://github.com/Litchy88/Atlas-Menu), an optional shared menu.

## 🧪 Testing

Played on the developer's PC. Version 1.0.0 and earlier were played with VODKA 0.9.0 and VISE 0.9.1:

- **Version 1.1.2:** several sessions with VODKA 0.9.2 and VISE 0.9.7, with Lucia: the custom ringtone was selected and played in the phone menu, with no error in the log. Incoming calls and text messages were not checked again.
- **Version 1.1.1:** a short session with VODKA 0.9.2 and VISE 0.9.7, with Lucia: the custom ringtone played in the headset and on a DualSense connected by USB.
- **Version 1.0.0:** the menu line, a game ringtone and the custom ringtone, with Lucia.
- **Development versions:** the menu and custom ringtones with both characters, one incoming call with each, and text messages with Lucia.

Text messages with Jason were not checked in game.

Automated tests run the mod against a simulated game. They do not replace real gameplay testing, so feedback is welcome.

## ⚠️ Known Limitations

- GTA VI build 1.0.2.1 only. A game update will need a new version of the mod.
- The menu line is in French in every language.
- The game's effects volume slider may not change the volume of your MP3 files.
- Other phone notifications may share the text message sound, and would then use your file too.
- No text message sound was heard while the phone is open. The game does not request one.
- Mods that take over the same game audio functions may conflict.

## 💬 Join our Discord Community

Questions, ideas or bugs? Join us on [Discord](https://discord.gg/y5n4WAd8M)!

## 🐛 Bug Reports

Please open an [Issue](https://github.com/Litchy88/VI-Ringtones/issues) with:

- Your VI Ringtones, VODKA and VISE versions.
- Other installed mods.
- What happened, and how to reproduce it.
- The `[VI Ringtones]` lines from `vise.log`. Copy the file before restarting the game, because it is erased at every launch.

Please remove personal information from your logs before uploading them.

## 🗑️ Uninstallation

Close the game and VODKA, then delete `plugins/VI_Ringtones.asi` and the `plugins/VI_Ringtones` folder. Back up your MP3 files first.

Do not delete the entire `plugins` directory, as other mods depend on it.

## 🛠️ Source Code

The full source is in `src`. See [BUILD.md](BUILD.md) to compile it and run the tests.

## 🤝 Credits

- **Litchy** — VI Ringtones project, design and in-game testing.
- **Claude (Anthropic)** — Programming assistance.
- **VISE developers** — Modding framework (MIT).
- **VODKA developers** — Runtime and game compatibility.
- **c4k3ss** — [GTA-VI-Spotify-Radio](https://github.com/c4k3ss/GTA-VI-Spotify-Radio), audio research (MIT).
- **Daimy** — [Ringtone6](https://github.com/itzdaimy/Ringtone6), ringtone identifiers (MIT).

Original code is under the [MIT license](LICENSE). Third-party licenses are in [CREDITS.txt](CREDITS.txt).

## 📜 Disclaimer

VI Ringtones is an unofficial, community-created project. It is not affiliated with, endorsed by or sponsored by Rockstar Games or Take-Two Interactive. It contains no game files and no music. All trademarks belong to their respective owners.

This project is intended for single-player use.

## ❤️ Support

If you enjoy the mod, consider leaving a ⭐ on the repository. You may also like [Leonida Atlas](https://github.com/Litchy88/Leonida-Atlas), an interactive in-game map for GTA VI.

**Enjoy your ringtones! 📱🌴**
