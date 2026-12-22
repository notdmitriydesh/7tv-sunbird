# 7TV for Sunbird

[Русский](README.md) · English

This Sunbird plugin adds a **7TV** button next to the Discord message box on Windows x64. Search emotes by name, save favorites, and browse the last 30 emotes you sent. Each emote is sent as a link to an image on the 7TV CDN.

**[Download 7TV for Windows x64](https://github.com/notdmitriydesh/7tv-sunbird/releases/latest)** · Under **Assets**, choose the file ending in `-win64.zip`. The **Source code** archives do not include the compiled DLL.

![7TV emote picker with a search box and an enlarged emote preview](Direct2D-preview.png)

## Install or update

1. Install Sunbird and run it at least once. Then quit Discord completely from the system tray.
2. Extract the entire ZIP to a separate folder and run `Install-7TV.cmd`. When updating, the installer saves the previous script as a `.bak` file.
3. Start Sunbird and enable the plugin. Sunbird will ask for permission to run native code for the image grid. Grant it only if you trust the build. If you decline, you can still use the text picker.
4. Click **7TV → Наборы** (Sets). Enter a Twitch username, a 7TV emote set URL, or a set ID, then click **Добавить набор** (Add set).

The plugin interface is in Russian. The instructions below use the labels you’ll see in Discord.

### Manual installation

If Windows blocks the PowerShell script, quit Discord and follow these steps.

1. Open `%LOCALAPPDATA%\DiscordPhoenix\sunbird` in File Explorer.
2. Back up `plugins\7tv.js` if it exists, then copy the new `7tv.js` into `plugins`.
3. Copy `7tv-picker.dll` into `native`. Create the folder if needed.
4. Open the new `7tv.js` in a text editor and find `const pickerHash`. Rename the DLL copy to the 64 characters between the quotes followed by `.dll`. Keep the extension only once.
5. Follow steps 3 and 4 under [Install or update](#install-or-update) to enable the plugin and add a set.

## Controls

- Hover over an emote to see a larger preview.
- **Left-click** or press **Enter** to send the link to the current channel immediately.
- **Right-click** or press **Shift+Enter** to add or remove a favorite.
- By default, the plugin replaces a message with a link only when the entire message matches an emote name, including capitalization. For example, if your set contains `hiii`, sending `hiii` posts the link, while `hello hiii` stays as text. To turn this off, open **Наборы** (Sets) and disable **Заменять имена смайликов при отправке** (Replace emote names when sending).

## Permissions and data

The plugin checks outgoing text for emote names and uses the Discord API to send the selected link. It looks up Twitch channels through `api.ivr.fi`, loads emote sets from `7tv.io`, and fetches images from `cdn.7tv.app`. Sunbird stores your sets, favorites, and recent emotes locally.

## Uninstall or roll back

Quit Discord and open `%LOCALAPPDATA%\DiscordPhoenix\sunbird`. To uninstall, remove `plugins\7tv.js`. If you also want to remove the DLL, first note the `pickerHash` value in the script, then delete only the matching `.dll` file from `native`.

To roll back instead, replace `plugins\7tv.js` with the saved `.bak` file and rename it to `7tv.js`.

## Build and test

Building the DLL requires Visual Studio 2022 Build Tools with the x64 C++ tools, the Windows SDK, and CMake. The JavaScript tests require Node.js. Run these commands in PowerShell from the repository root.

```powershell
.\native\build.ps1
node --test 7tv.test.js
.\native\build.ps1 -Test
node 7tv.test.js --live
```

The build script downloads libwebp 1.6.0, verifies the archive’s SHA-256 checksum, builds the DLL, and updates `pickerHash` in `7tv.js`. The native test and the `--live` test require internet access. The tests do not send messages to Discord.

The build includes [libwebp](libwebp-LICENSE.txt). See [libwebp-PATENTS.txt](libwebp-PATENTS.txt) for the patent license terms.
