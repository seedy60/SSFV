# SSFV, Seedy's Street Fighter V accessibility mod

SSFV is an accessibility mod for Street Fighter V on PC. It reads the game's menus, prompts and fight information aloud, so blind and visually impaired players can play the game.

The mod is written in C++ and runs directly inside the game. Copy a few files into the game folder and start the game as normal. You do not need Python or an external script. SSFV was inspired by Skluttrell's [Killer Instinct access mod](https://github.com/skluttrell/killer-instinct-accessibility-mod). [Another accessibility mod for Street Fighter V](https://github.com/Kongster90/Street-Fighter-V-Access) exists, but it needs Python and a separate script.

## Features

* Reads menus, prompts and other on-screen text aloud.
* Speaks your health, V-Gauge and Critical level, your opponent's health, V-Gauge and Critical level, and the fight clock.
* Includes a character radar that plays beeps to show where your opponent is.
* Has hotkeys for your character's Critical Art, V-Skill and V-Trigger.
* Works through NVDA, JAWS or another supported screen reader with Prism, or through Windows speech (SAPI).
* The mod watches for either the Capcom license agreement screen or the 'Connecting to the server' stage of the loading process and automatically focuses on the game. This works around screen reader users having to Alt Tab to and from the game Window multiple times to get proper focus on it.

## System requirements

* A PC with 64-bit Windows 10 or 11.
* Street Fighter V from Steam.
* A screen reader supported by Prism, such as NVDA or JAWS, or a Windows speech voice.
* Visual Studio 2022 with the C++ workload, only if you want to compile the mod yourself.

## Download

[Download the latest SSFV release](https://github.com/seedy60/SSFV/releases/latest/download/SSFV.zip).

## Installing

1. Download SSFV.zip from the releases page.
2. Extract the zip file to a folder of your choice with [7-Zip](https://7-zip.org/) or the zip utility built into Windows.
3. Run install.exe.

The installer copies `xinput1_3.dll`, `prism.dll`, `ssfv.ini` and a small marker file into `StreetFighterV\Binaries\Win64`. If your game is in a different folder, run install.exe with `-GamePath` and the path to your game folder. Start Street Fighter V normally through Steam.

If `xinput1_3.dll` already exists in the game folder, for example from SF5DInput, the installer keeps a copy as `xinput1_3.dll.before-ssfv`. No two files or folders can have the same name in Windows, so remove SF5DInput before you use SSFV.

## Updates

When Street Fighter V starts, the mod checks for a new release. If one is found, it asks to install it for you when you close the game. Press Control + Shift + U by default to accept the update. You can change the key with `update_key` under `[hotkeys]` in `ssfv.ini`.

## Compiling from source

1. Install Visual Studio 2022 with the C++ workload and Git for Windows.
2. Press Windows + R, type powershell and press Enter.
3. Run these commands:

    ```powershell
    git clone https://github.com/seedy60/SSFV
    cd SSFV
    .\build.ps1
    ```

Then run `.\install.ps1` to copy the mod into the game folder. The script accepts `-GamePath` if your game is somewhere else.

## Getting past the legal stuff

When you run Street Fighter V for the very first time, you have to agree to the Capcom license agreement and privacy policy. SSFV reads these screens.

For the license agreement, simply scroll left to I aggree and hit A on an Xbox controller, X on a Playstation controller.

For the privacy policy, the mod will read the first paragraph of text. Hold Down Arrow on the D pad for about five seconds until you hear a clicking sound from the game, scroll left until you hear I agree, and hit A or X.

After you agree to the legal stuff that nobody reads, some informational pop-ups will appear regarding the game and its features compared to the previous title. There are quite a few of these pop-ups. Twenty of them to be exact. Press B or Circle nineteen times, then press A or X to close the health advisory.

If you're connected to the Capcom Fighters Network, you might see two or three current missions pop-ups when you load the game. Press B or Circle to dismiss them.

## Keys

The hotkeys work while Street Fighter V has focus. They are released when you switch to another program, so other programs can still use the same keys. The fight readout keys and the update key can be changed in `ssfv.ini`. The table shows the default keys.

| Key | Action |
| --- | --- |
| Ctrl+Shift+R | Repeat the last announcement |
| Ctrl+Shift+Down | Next line of the last announcement |
| Ctrl+Shift+Up | Previous line |
| Ctrl+Shift+A | Read everything on screen, in reading order |
| Ctrl+Shift+M | Turn menu narration on or off |
| Ctrl+Shift+I | Status: fields read, sweep time, speech backend (for testing) |
| Ctrl+Shift+S | Save a snapshot of every field to a file |
| Ctrl+Shift+X | Stop speaking |
| Ctrl+Shift+U | Install the offered update when you close the game |
| Ctrl+Shift+H | Read your health, V-Gauge and Critical level |
| Ctrl+Shift+O | Read the opponent's health, V-Gauge and Critical level |
| Ctrl+Shift+C | Read the fight clock |
| Ctrl+Shift+P | Turn the character radar on or off |
| Ctrl+Shift+D | Read the opponent's direction and distance |
| Ctrl+Shift+F1 | Play the current character's Critical Art macro |
| Ctrl+Shift+F2 | Play the current character's V-Skill macro |
| Ctrl+Shift+F3 | Play the current character's V-Trigger macro |

The last three keys play the current character's Critical Art, V-Skill or V-Trigger. They are meant for players who find complex inputs hard, such as players with fine motor or cognitive disabilities. Furthermore, they do not simply play the game for you. You still have to do basic attacks. You still have to combo and chain your attacks. You still have to block, jump, dodge and weave to defend yourself. You still have to plan for the best moment to pull off a super move.

SSFV was built with a simple rule: if you cannot put aside your toxicity for five minutes, you are the one who should be locked out of the fighting game community, not the people you call a skill issue and a retard. While simply typing that word makes me sick, bleeping it out would minimize the damaging impact that this type of language has on those on the receiving end. I have seen that toxicity myself as a disabled gamer, and it is why I have point blank refused to play multiplayer fighting games since 2016.

## Character radar

The character radar plays short beeps during a fight so you can tell where your opponent is. The beeps get faster as your opponent gets closer. The pitch rises as your opponent goes above you, such as when you crouch or your opponent jumps. The beeps also pan to your opponent's side. I.E. if you hear the beeps in your right ear, your opponent is to the right.

Press Ctrl+Shift+P to turn the radar on or off. Press Ctrl+Shift+D to hear your opponent's position in words, such as "to the left and below you".

## Settings

`ssfv.ini` sits beside the mod in the game folder. Open it in a text editor such as Notepad. Save your changes and restart the game to apply them.

| Setting | Default | Meaning |
| --- | --- | --- |
| `narration` | 1 | Read menus aloud when the game starts |
| `poll_ms` | 80 | How often the mod checks the screen, in milliseconds |
| `scan_ms` | 400 | How often the mod looks for new on-screen text, in milliseconds. Lower is faster but uses more CPU |
| `announce_delay_ms` | 80 | How long a selection must stay still before it is spoken, in milliseconds |
| `speech_backend` | `auto` | `auto` lets Prism choose the screen reader or voice. A Prism backend name such as `nvda` or `jaws` forces that backend. `sapi` uses Windows speech directly |
| `speech_rate` | 0 | Windows speech rate, from -10 to 10. Prism ignores it |
| `narrate_in_background` | 0 | Keep reading when the game is not in focus |
| `log_fields` | 0 | Write every field of every announcement to the log, for testing |
| `read_blurbs` | 0 | Read long descriptions, such as Arcade character stories |

Speech output is set under `[general]`. Use `auto` to let Prism pick a backend, a Prism backend name such as `nvda` or `jaws` to force that screen reader, or `sapi` to use Windows speech directly.

```ini
[general]
speech_backend=auto
```

### Radar settings

Radar settings live under `[radar]`. `enabled` turns the radar on or off, and `volume` sets its loudness from 0 to 100. `range` is the width of the stage in world units. `height` is the height difference at which the pitch reaches its top note. `near_ms` and `far_ms` are the time between beeps at point-blank range and at full range, in milliseconds. `base_hz` is the base pitch, in hertz. The defaults are 35, 1800, 220, 120, 650 and 520.

### Fight readout keys

Fight readout keys live under `[hotkeys]`: `your_stats`, `opponent_stats` and `fight_clock`. The same section holds `update_key`, the key that accepts an offered update. A key can be a letter, a digit, `F1` to `F24`, or `UP`, `DOWN`, `LEFT`, `RIGHT`, `SPACE`, `TAB`, `ENTER`, `INSERT`, `DELETE`, `HOME`, `END`, `PAGEUP` or `PAGEDOWN`. A key cannot be the same as another Ctrl+Shift binding. The defaults are `H`, `O`, `C` and `U`.

```ini
[hotkeys]
your_stats=H
opponent_stats=O
fight_clock=C
update_key=U
```

### Macros

Macro settings live under `[macros]`. `enabled` turns the macros on or off. `critical_key`, `vskill_key` and `vtrigger_key` set the macro keys, which are pressed with Ctrl+Shift. The defaults are `F1`, `F2` and `F3`. `step_ms` is the delay between direction steps, in milliseconds. `hold_ms` is how long a direction in square brackets is held, in milliseconds. `critical`, `vskill` and `vtrigger` are the default inputs for characters without their own section.

The macros assume the game's default keyboard layout: WASD to move, G, H and J for punches, and B, N and M for kicks.

Each character can have a section named `[macros.<name>]`, using the name on the health bar. For example:

```ini
[macros.RYU]
critical=236236P

[macros.GUILE]
critical=[4]646P
```

Directions are numpad directions, as if your character faces right. The macro reverses them when your character faces left. `236` is quarter-circle forward, `214` is quarter-circle back, `[4]6` is charge back then forward, and `720` is two full rotations. `P` is heavy punch and `K` is heavy kick. `LP`, `MP`, `HP`, `LK`, `MK` and `HK` are exact buttons.

`ssfv.ini` includes a Critical Art section for every character with a fixed input. V-Skill and V-Trigger use the default inputs for every character. Eleven copies the opponent's move, so it has no Critical Art section. Guile's preset charges back once for his `4646P` motion, and Zangief's `720P` expands to two full rotations.

## Log

SSFV writes a log to `ssfv-native.log` beside the DLL. It records the speech backend, each screen check and each announcement. Set `log_fields=1` in `ssfv.ini` to include every field of every announcement. This is only for testing.

## Supporting Seedy

Please consider making a small donation to support the hours of work and testing that goes into making this awesome fighting game as accessible as possible for the blind.

* [GitHub Sponsors](https://github.com/sponsors/seedy60)
* [Ko-Fi](https://ko-fi.com/seediffusion)
* [Patreon](https://patreon.com/seediffusion)

If you cannot give financial support, simply sharing the mod around also helps.