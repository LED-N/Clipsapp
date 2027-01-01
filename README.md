<p align="center">
  <strong>English</strong> · <a href="README.fr.md" lang="fr">Français</a> &nbsp; · &nbsp; <a href="#installation">Installation</a> · <a href="#shortcuts">Shortcuts</a> · <a href="CHANGELOG.md">Changelog</a>
</p>

<p align="center">
  <a href="#demo"><img src=".github/readme/cover-en.jpg" width="100%" alt="Clipsapp 1.0 — Your clips, on your PC. Watch the 35-second demo."></a>
</p>

<p align="center">
  <a href="https://github.com/LED-N/Clipsapp/releases/latest/download/Clipsapp-Setup-x64.exe"><img src=".github/readme/install-en.png" width="340" alt="Download the Clipsapp installer for Windows x64"></a>
  <br><sub>Windows 10 22H2 / 11 · x64 &nbsp; · &nbsp; <a href="https://github.com/LED-N/Clipsapp/releases/latest">Release notes and checksums</a></sub>
</p>

Turn on **Replay** before you play. After a great save or a close finish, press <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>F10</kbd>. **Clipsapp** saves the last minute to a folder on your PC and keeps recording the next one. No account required.

## Demo

https://github.com/user-attachments/assets/d2c26e8a-2197-4f99-99c9-c1e8896f1c80

## Find last night’s play

Choose **Yesterday** or a game. Hover over a thumbnail to check the action, then double-click to edit. Remember a play but forgot the filename? Search for a word from a bookmark.

[![Seven clips grouped by date. Temple ace is selected, with its preview and bookmarks below.](.github/readme/library-en.png)](.github/readme/library-en.png)

## From 30 seconds to 12

Set the start with <kbd>I</kbd> and the end with <kbd>O</kbd>. Here the cut runs from 00:12 to 00:24. Under **Audio**, the game stays at 90%, the mic drops to 65% and the Discord track is muted. The original stays in your library.

[![The editor with a 12-second selection, three waveforms and the audio mixer.](.github/readme/editor-en.png)](.github/readme/editor-en.png)

**Export locally** saves a video, a GIF or just the audio (M4A, MP3 or WAV).

<details>
<summary><strong>Record the game, mic and chat separately</strong></summary>

Before you record, stop Replay and any active recording. Open **Settings → Audio tracks** and drag each output to a different track. Two sources recorded together cannot be separated later.

[![Game, microphone and Discord each routed to a different track.](.github/readme/routes-en.png)](.github/readme/routes-en.png)

</details>

## Compress a whole selection

Select clips from different games and click **Compress**. With **Balanced** selected, Clipsapp estimates that these four clips will shrink from **7.1 MB to 5 MB**. The table shows how much you could save on each file.

[![The compressor estimates a 2.1 MB saving across four selected clips. Keep originals is selected.](.github/readme/compressor-en.png)](.github/readme/compressor-en.png)

**Keep originals** is the default. To free up space, choose to move the originals to the Recycle Bin after Clipsapp checks each compressed file.

## Send a file or share a link

Open **Share** from the library or the editor. Here’s the same 12-second play, ready to send.

<p align="center">
  <a href=".github/readme/sharing-en.png"><img src=".github/readme/sharing-en.png" width="55%" alt="GoFile and Catbox in the Share clip panel, with audio included."></a>
  <a href=".github/readme/discord-en.png"><img src=".github/readme/discord-en.png" width="42%" alt="The 2.9 MB copy is ready to drag into Discord."></a>
</p>

- **Discord** — Choose **Copy for Discord**, set a size limit and drag the copy into chat before closing the panel. Clipsapp creates the temporary file on your PC.
- **GoFile** — Upload one clip and copy a link that opens a video player in the browser.
- **Catbox** — Get a direct video link. Over 200 MB, choose **Compress and upload** to send a smaller copy.

For GoFile and Catbox, choose whether to include audio before uploading. Anyone with the link can watch or download the video.

## Set up your replay

In **Settings → Capture and replay**, choose your screen or window, resolution and frame rate. This setup keeps the last **60 seconds at 1440p and 60 fps** in memory. Prefer a longer replay? Choose up to 10 minutes and switch the buffer to disk.

[![Capture settings with a rally game in the source preview, NVENC H.264 and a 60-second replay buffer.](.github/readme/settings-en.png)](.github/readme/settings-en.png)

## Keep your hands on the controller

In **Settings → Shortcuts**, choose a button or combo for each action. In these examples, **L1 + R1** saves a replay on DualSense. Clicking the right stick (**RS**) takes a full-screen screenshot on Xbox.

<p align="center">
  <a href=".github/readme/controller-en.png"><img src=".github/readme/controller-en.png" width="49%" alt="DualSense with L1 and R1 highlighted for Save replay."></a>
  <a href=".github/readme/xbox-en.png"><img src=".github/readme/xbox-en.png" width="49%" alt="Xbox controller with the right stick selected for full-screen screenshots."></a>
</p>

Clipsapp remembers both shortcuts for each controller, including [DualShock 4](.github/readme/dualshock-en.png) and [Steam Controller](.github/readme/steam-en.png). Xbox and XInput profiles follow the player number.

## Make it yours

Open **Settings → Appearance** to switch between Clipsapp, Violet and Night, adjust motion or change notification sounds. Save up to four custom themes and share a theme code with a friend.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset=".github/readme/themes-en.png">
  <img src=".github/readme/themes-en.gif" width="100%" alt="The Appearance page changes from Clipsapp to Violet, Night and back.">
</picture>

## Installation

1. On **64-bit Windows 10 22H2 or Windows 11**, run `Clipsapp-Setup-x64.exe`. Use a Direct3D 11 GPU with a supported hardware encoder and up-to-date drivers.
2. Choose English or French, an install folder and your startup and update preferences.
3. Check **Settings → Capture and replay**. Pick a replay duration from 15 seconds to 10 minutes. Use **Recording** to capture an entire match.

**Using the portable 0.8.5 release?** Update from inside Clipsapp and follow the setup wizard. Keep the existing folder until the migration finishes. Your clips, bookmarks and drafts stay in place.

## Shortcuts

| Default | During a game |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>F10</kbd> | Save the current replay |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>F9</kbd> | Start or stop recording |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>F8</kbd> | Add a bookmark |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>F11</kbd> | Capture the selected screen or window |
| <kbd>Print Screen</kbd> | Draw a capture region |

<details>
<summary><strong>Annotate a screenshot and paste it into chat</strong></summary>

Each screenshot is saved as a PNG. By default it also goes to the clipboard, ready to paste with <kbd>Ctrl</kbd> + <kbd>V</kbd>. Use **Screenshots** to crop or annotate it. If Windows already uses Print Screen, assign a different key in **Settings → Shortcuts**.

[![An arrow and a box highlight an opponent at the temple gate.](.github/readme/screenshot-en.png)](.github/readme/screenshot-en.png)

</details>

<details>
<summary><strong>Build and test on Windows</strong></summary>

Install [7-Zip](https://www.7-zip.org/) and run these commands in PowerShell from the repository root.

```powershell
.\scripts\bootstrap-windows.ps1
.\scripts\bootstrap-setup.ps1
.\scripts\build-windows.ps1 `
    -Test -CheckPackage -Setup
.\scripts\test-setup.ps1
```

</details>

<p align="center"><a href="https://github.com/LED-N/Clipsapp/issues">Report a bug</a> · <a href="THIRD_PARTY.md">Third-party licenses</a></p>
