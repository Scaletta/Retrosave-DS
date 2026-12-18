# Retrosave DS

Cloud saves for your Nintendo DS: [retrosave.games](https://retrosave.games)

Retrosave DS is a homebrew app that backs up and syncs your game saves over
WiFi. Play on one console, sync, and carry on from the same save on another.
Every sync keeps a version history, so a broken or overwritten save can be
rolled back.

> **Beta.** It works on real hardware, but keep your own copy of saves you
> care about while it's in beta.

## Features

- **Two places to keep saves:** a free [Retrosave account](https://retrosave.games),
  where you can browse, download and restore saves in the browser, or your
  own Google Drive (the app can only see the files it created).
- **Finds your saves:** scans the card for `.sav` files and shows each game
  with its title and icon, read from the ROM next to the save.
- **Version history:** every upload is a new version. Pick any older one to
  roll back to; the current save is backed up first.
- **Never overwrites without asking:** when a save changed on two consoles,
  you choose which one to keep, and the other stays in the history.
- **Restore:** saves that are only in the cloud can be copied to the card.
- **Optional auto sync** when the app starts (off by default).
- **Sign in with a code:** scan the QR code or open the link on your phone
  and enter the code shown on the DS. No typing passwords on the console.
- **Updates itself:** when a new version is out, the app offers to download
  it, checks its signature and replaces itself.
- **Secure:** HTTPS with certificate checks for every connection.

## Supported consoles

| Console / mode | WiFi networks |
| --- | --- |
| DS, DS Lite, DSi in DS mode | Open or WEP only |
| DSi in DSi mode | Open, WEP, WPA, WPA2 |

- **Flashcarts** with a DLDI driver (most of them, including the DSpico).
- **DSi SD card**, started with [TWiLight Menu++](https://github.com/DS-Homebrew/TWiLightMenu)
  and Unlaunch. This runs the app in DSi mode, which is the way to use WPA2
  networks.
- **melonDS** for testing (see [Development](#development)).

Set up WiFi in the console's own settings first. On a DSi, WPA2 networks go
in the "Advanced setup" slots of the system settings. Some old flashcarts
start homebrew in DS mode even on a DSi; then only open and WEP networks work.

## Install

1. Download `Retrosave.nds` from the
   [latest release](https://github.com/Scaletta/retrosave-ds/releases/latest).
2. Copy it anywhere on your flashcart or DSi SD card.
3. Start it. The first time, pick where your saves go and sign in with the
   code shown on the bottom screen.

From then on the app tells you when there's a new version and updates
itself. This needs a loader that tells the app where its `.nds` is
(TWiLight Menu++, Unlaunch and most flashcart menus do). Otherwise copy the
new release over the old file by hand.

## Using it

The top screen shows the selected save and its history; the bottom screen
lists your saves and can be used with touch.

| Button | Action |
| --- | --- |
| Up / Down, Left / Right | Select a save, or move a page |
| A | Sync everything; on a conflict, choose which save to keep |
| X (or tap the selected save) | Versions: roll back to an older one |
| Y | Restore a save that's only in the cloud to the card |
| B | Scan again |
| SELECT | Settings: auto sync, Retrosave account or Google Drive, which card to scan, versions to keep, sign out |
| START | Exit |

The app keeps its files in `/retrosave` on the card, including a log in
`/retrosave/log.txt`. Optional settings go in `/retrosave/config.ini`; see
[`config.example.ini`](config.example.ini) for all of them (folders to scan,
console name, update check and more).

## Privacy

With a Retrosave account, saves are stored on retrosave.games together with
each game's title, game code and icon, so the website can show them. With
Google Drive, saves go to your own Drive and the app only gets access to the
files it created itself (`drive.file` scope). See the
[privacy policy](https://retrosave.games/privacy).

## Development

### Building

The build uses [BlocksDS](https://blocksds.skylyrac.net) plus these packages:

```sh
wf-pacman -Sy toolchain-gcc-arm-none-eabi-zlib blocksds-mbedtls blocksds-libcurl
make
```

Real hardware needs DSWiFi fixes that aren't in a BlocksDS release yet;
`tools/build-blocksds.sh` builds BlocksDS from source with them (CI does the
same). Set `BLOCKSDS` in `local.mk` to use it.

Unit tests for the sync core run on a PC: `make -C tests`. UI previews can be
rendered on a PC with `make -C tools/preview`.

Every push is built by GitHub Actions; the `.nds` is in the run's artifacts.

### Fast loop with melonDS

1. Install BlocksDS in WSL (Ubuntu) with `wf-pacman` and the packages above.
2. Copy `local.mk.example` to `local.mk` and set the path to `melonDS.exe`.
3. In melonDS, enable DLDI with "Sync SD to folder" and set WiFi to
   "Indirect mode". Put `retrosave/config.ini` in that folder.
4. Run `make run`: it builds and starts the ROM in melonDS (DS mode).

### Google client (one time)

Users sign in with their own Google account and their saves go to their own
Drive. The app itself needs one OAuth client, which is built into the `.nds`:

1. In <https://console.cloud.google.com>, create a project and enable the
   **Google Drive API**.
2. Set up the OAuth consent screen (user type **External**) and set its
   publishing status to **In production**. In "Testing" only test users can
   sign in and logins expire after 7 days.
3. Create an OAuth client of type **TVs and Limited Input devices**.
4. Add its ID and secret as the repository secrets `SAVESYNC_CLIENT_ID` and
   `SAVESYNC_CLIENT_SECRET` (for CI builds), and/or in `local.mk` for local
   builds. Run `make clean` after changing them.

For device sign-in Google treats the client secret as not confidential, so
shipping it in the app is expected. A user can still use their own client
with `client_id`/`client_secret` in `/retrosave/config.ini`.

When signing in to Google Drive, the QR code opens `retrosave.games/google`
(or your `server_url`), which shows the code with a copy button and a link to
google.com/device; Google's own page can't take the code from a link.

### Retrosave account

The console is linked to an account once with a code, like the Google
sign-in. The token is kept in `/retrosave/account_token.txt` and the account
has its own manifest (`manifest_account.txt`). The console links as an `nds`
device and only ever sees DS saves. `server_url` in `config.ini` points the
app at another server.

### Releases and self-update

On start the app asks retrosave.games (or your `server_url`) for the newest
release. If it's newer, the app offers to
update: it downloads the new `.nds` next to the running one
(`Retrosave.nds.new`), checks its size, SHA-256 and ECDSA signature, reads it
back from the card, then renames the old file to `.bak` and the new one into
place. The next start deletes the `.bak`. `check_updates = 0` in
`config.ini` turns the check off.

One-time setup:

1. `tools/gen_update_key.sh` creates the signing key
   (`~/retrosave-update-key.pem`; keep it safe and out of the repository) and
   writes its public half to `source/update_key.h`. Commit that header.
2. Add the private key as the `UPDATE_SIGNING_KEY` secret:
   `gh secret set UPDATE_SIGNING_KEY < ~/retrosave-update-key.pem`.

To release, push a tag: `git tag v0.1.1-beta && git push origin v0.1.1-beta`. The
workflow builds with that version, signs the `.nds` and publishes a GitHub
release with `Retrosave.nds`, `.sha256` and `.sig`. If a release with that
tag already exists, it adds the files to it. Don't mark it as a pre-release,
or `latest` won't see it.

## Credits

Built with [BlocksDS](https://blocksds.skylyrac.net), libnds, DSWiFi,
[Mbed TLS](https://www.trustedfirmware.org/projects/mbed-tls/), libcurl and
[QR Code generator](https://www.nayuki.io/page/qr-code-generator-library).
The UI font is [Inter](https://rsms.me/inter/) (SIL Open Font License, see
`licenses/`).

## License

Retrosave DS is free software under the [GNU General Public License v3.0](LICENSE).
You may use, change and share it, as long as what you share stays under the
same license with its source code. The Inter font (`licenses/`) and the
QR code library in `source/third_party` keep their own licenses.
