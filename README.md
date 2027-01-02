<img src="branding/pingberry.svg" width="96" alt="">

# Pingberry

A [Matrix](https://matrix.org) client for BlackBerry 10. An independent app, not made by Matrix or BlackBerry. Free software, by Bigfoot Creations.

![Platform](https://img.shields.io/badge/Platform-BlackBerry%2010-000000?logo=blackberry)
![OS](https://img.shields.io/badge/OS-10.3.1%2B-blue)
[![Release](https://img.shields.io/github/v/release/tranquilbigfoot/pingberry)](https://github.com/tranquilbigfoot/pingberry/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/tranquilbigfoot/pingberry/total)](https://github.com/tranquilbigfoot/pingberry/releases)
![License](https://img.shields.io/github/license/tranquilbigfoot/pingberry)
![Status](https://img.shields.io/badge/Status-Experimental-yellow)

>> This project is heavily AI-assisted, with usage of Claude and Mistral Vibe. This enabled end-to-end encrypted Matrix chats and voice/video calls to BlackBerry 10.

<img src="branding/screenshots/classic-dark/04-direct-messages.png" width="240" alt="The list of direct messages on a Classic"> <img src="branding/screenshots/classic-dark/05-chat-cards.png" width="240" alt="A chat with messages on cards"> <img src="branding/screenshots/classic-dark/08-emoji.png" width="240" alt="Emoji below the message box">

<img src="branding/screenshots/touch-light/05-chat-cards.png" width="178" alt="A chat on a touch phone, in light mode"> <img src="branding/screenshots/touch-light/09-room-bubbles.png" width="178" alt="A room with messages in bubbles"> <img src="branding/screenshots/touch-light/10-contacts.png" width="178" alt="Contacts as a grid of pictures"> <img src="branding/screenshots/touch-light/13-chat-theme.png" width="178" alt="Choosing the look of the chats">

The people in the pictures are made up.

Written in C++ and QML with Cascades and Qt 4.8. Encryption is done by [libolm](https://gitlab.matrix.org/matrix-org/olm).

## Encryption and privacy

- Encrypted chats, with key backup in both directions and verification by comparing emoji
- Messages only go to devices that their owners verified, for people who do that, and a note when someone's signing key changes
- Photos are sent without the location and camera data in them, unless you turn that off

## Chats and rooms

- Direct messages, rooms and spaces, invites, search. A group with a name is among the rooms, also while only one other person is in it
- New rooms, encrypted or not, with people invited from the start
- Details of a room: its members, invites, and what it notifies about
- A note in rooms that were replaced by a newer one, with the way there
- Threads on pages of their own, with a note in the chat when something is new in one
- Pinned messages, and marking chats as unread, in step with other apps

## Messages

- Formatted text: bold, italic, code, lists, quotes and headings, written with Markdown
- Mentions: type @ and choose someone. Links can be tapped, and those to Matrix rooms and people open in the app
- Replies, reactions, edits, voice messages, and photos, videos and files with their captions
- Search in a chat, and jump to the message that a reply is about
- Who has read your messages in groups: their faces in the Modern style, and a list when you tap those, or the ticks in the Native style
- Several photos can be sent at once

## People and contacts

- Contacts as a grid of pictures, with their status messages, and one of your own, with an emoji. It works together with Sable
- The phone's own contacts: people with a Matrix address in them are among the contacts, and others can be saved there. Nothing in them is sent anywhere
- Who is online or was last seen in direct chats, and a choice whether others see it of you
- Your own name and picture, also different ones for single rooms
- Profiles of other people: tap their picture or name, to write to them or block them
- Favourites and low priority, blocking people, and reporting messages and rooms

## Emoji

- Emoji below the message box, so that you can type and add them in turn
- Emoji by Google, or Twemoji
- Your own choice of emoji for quick reactions

## Calls

- Voice calls as Element Call, Element X and Sable make them, also with several people. They need a server that has LiveKit; sound and video are encrypted from device to device
- Video in them, of one person at a time, in H.264 as Sable sends it or VP8 as Element X does
- Voice and video calls to older apps, with one person, in the older way of Matrix that Element also knows. The camera is off when you answer, unless you choose otherwise. They can be turned off
- PING!!!, which makes the other phone buzz

## Accounts

- On pingberry.online, a PIN such as 2BF1C34A is enough to find someone
- Signing up there with the phone's PIN, with a recovery key that has to be saved as a file
- Several accounts, each with its own colors. One is in use, and the others can receive messages too. With two or more, the tab menu has a quick way to switch

## Notifications and the Hub

- Notifications, also while the app is minimised or closed, a tab in the BlackBerry Hub, and a mark on the icon for unread chats
- Muting a chat for some hours, and clearing downloaded media

## Appearance and languages

- Messages on cards with the picture of who wrote them (the Native style), or in modern bubbles
- Tighter spacing on phones with a 720 x 720 screen, such as the Q10 and Q20
- Welcome pages before the first login, also in Settings, Help and about
- In English, German, French, Spanish (Mexico), Portuguese (Brazil) and Vietnamese, following the phone's language

## Installing

You need a phone with BlackBerry 10.3.1 or later. It was tried on a Q20 (Classic), and in the simulator with a full touch screen like that of the Z10. The phone has to be rooted, for example with [Autoroot V4](https://bb10.root.sx/blog/autoroot-v4): apps can't be signed for BlackBerry 10 any more, and only a rooted phone takes unsigned ones.

1. Get the newest `.bar` file from the Releases of this project, and only from there.
2. Install it on the phone. A newer build installs over the old one and keeps your accounts.
3. Open Pingberry, and log in with a Matrix account that has a password. If someone gave you an invite code, you can get a Pingberry PIN instead: the PIN of your phone becomes your address on pingberry.online.
4. For your older encrypted messages, enter your recovery key or compare emoji with another device.

Before you start, read [Good to know](GOOD-TO-KNOW.md): what doesn't work yet, what is stored on the phone, and how to report a security problem.

## Building

On Windows (for Linux, see below), you need the BlackBerry 10 Native SDK 10.3.1, Java, and Git Bash. These steps expect the SDK in `C:/bbndk`. Momentics, the IDE, is not needed.

```bash
export QNX_HOST=C:/bbndk/ndk/host_10_3_1_12/win32/x86
export QNX_TARGET=C:/bbndk/ndk/target_10_3_1_995/qnx6
export PATH="/c/bbndk/ndk/host_10_3_1_12/win32/x86/usr/bin:$PATH"

# Once, as arm/ is not in the repository
mkdir -p arm/o.le-v7/.obj
cd arm
qmake.exe -spec $QNX_TARGET/usr/share/qt4/mkspecs/blackberry-armv7le-qcc \
  CONFIG+=debug_and_release CONFIG+=device -o Makefile ../MatrixClient.pro

# Compile
make.exe -j4 release
cd ..

# Check the QML, which the compiler doesn't read. Needs Node.js.
node tools/check-qml.js

# Package. The IDE's own script does the same, but this needs no IDE.
java -cp "$(ls $QNX_HOST/usr/lib/*.jar | tr '\n' ';')" \
  com.qnx.bbt.nativepackager.BarNativePackager \
  -package arm/o.le-v7/Pingberry.bar bar-descriptor.xml \
  -configuration Device-Release -devMode
```

Raise `buildId` in `bar-descriptor.xml` for every build. New source files go in `config.pri`.

If the compiler stops with `mingw32_gt_pch_use_address`, the precompiled header is the problem, not the code. Put `#include "../../../precompiled.h"` in `arm/o.le-v7/.obj/MatrixClient`, empty the files `c` and `c++` in `arm/o.le-v7/.obj/MatrixClient.gch/`, and run make again.

After changing the colors in `branding/make-themes.js`, run it with Node.js 22.2 or later: `node branding/make-themes.js`.

### On Linux

The SDK comes in a Docker image from Docker Hub, `yamsergey/bb10-ndk:0.6` (a download of 4 GB, 11 GB on the disk). It is an unofficial copy of BlackBerry's SDK 10.3.1. You need Docker and Node.js:

```bash
bash tools/build-linux.sh        # or with another buildId: bash tools/build-linux.sh 220
```

This compiles the translations and the app, checks the QML, and packages `arm/o.le-v7/Pingberry.bar`. The first run downloads the image. To use another image, set `BB10_NDK_IMAGE`. If `arm/` is left from a build on Windows, delete it first.

To install the package on a phone and open it, turn on Development Mode in the phone's Settings, under Security and Privacy, and connect it with USB:

```bash
bash tools/push-linux.sh         # or over Wi-Fi: bash tools/push-linux.sh <address of the phone>
```

It asks for the phone's password and tries it once. **Too many wrong passwords erase a BlackBerry**, so don't repeat it without being sure.

## Translations

The app follows the phone's language (Settings → Language and input); there is no in-app choice. Shipped languages: German, French, Spanish (Mexico), Portuguese (Brazil) and Vietnamese, next to the English source text. The loader in `src/main.cpp` tries the exact locale (`es_MX`), then the language alone (`de`), then the regional file shipped for that language (`es` → `es_MX`, `pt` → `pt_BR`); without a match the app stays in English.

User-facing strings are wrapped in `qsTr()` in QML and `tr()` in C++. New strings must be wrapped the same way; debug logs, protocol keys and text that is sent to other devices stay unwrapped on purpose.

```bash
node tools/make-translations.js     # extract every qsTr()/tr() into translations/*.ts
cd translations && make release     # compile the .ts into assets/translations/*.qm (needs QNX_HOST)
```

`make release` must run before packaging the bar, because `bar-descriptor.xml` ships `assets/` whole and the `.qm` files live in `assets/translations/` (they are gitignored build output). `make update` in `translations/` runs the same Node script as above. The extraction is done by `tools/make-translations.js`, not by the SDK's `lupdate`: it also reads QML files and attributes C++ strings to the class of the enclosing function. Contexts are the QML file name without its ending (`main`, as Qt 4.8 looks it up; with `main.qml` nothing is found) or the C++ class name (`MatrixApi`).

The `.ts` files are edited in Qt Linguist or directly as XML. `translations/MatrixClient.ts` is the source catalog; `MatrixClient_<locale>.ts` are the languages (`de`, `fr`, `es_MX`, `pt_BR`, `vi`). The script keeps existing translations, adds new strings as unfinished, and marks disappeared ones as vanished. Placeholders (`%1`, `%2`) and leading spaces in fragments must be preserved in translations. The app's name and description in `bar-descriptor.xml` also carry `xml:lang` variants for the store listing.

Two things are deliberately not translated: text that goes over the wire to other devices (verification reasons, `PING!!!`), and text stored in the database (room names, member-event notes) — already-stored text keeps the language it was written in until it is regenerated.

## Tests on Linux

With Docker, the core of the app (logging in, syncing, sending, encryption, drafts, the database and the log) can be tested without a phone, against a made-up server that also fails on purpose:

```bash
bash tools/test-linux.sh            # everything, in under a minute; the first time takes some minutes
bash tools/test-linux.sh drafts     # one test
bash tools/test-room.sh             # sound and video through a real LiveKit server
bash tools/test-element.sh          # whole calls with Element's library, Synapse and LiveKit
```

The tests are in `tests/tests.cpp`, the server in `tests/server.js`. They use Qt 4.8 and libolm from Fedora, with stand-ins for the phone's key store and photo converter. The interface, the Hub, calls, and how BB10 reports a change of network still have to be tried on a phone.

## Trying it in the simulator

The BlackBerry 10.3.1 simulator runs in VMware Player, also as a Classic with 720 x 720 or a full touch phone. With the environment from above:

```bash
"/c/Program Files (x86)/VMware/VMware Player/vmrun.exe" -T player start "<path of BlackBerry10Simulator.vmx>" gui
node tools/demo-server.js &                       # a made-up Matrix server with invented people
bash tools/sim-build.sh                           # builds for the simulator, installs and opens it
node tools/sim.js "welcomeSheet.open()"           # runs JavaScript in main.qml
node tools/sim.js "shot picture.png"               # what the app shows, in the size of the phone
```

The app follows the language of the simulator, which can only be changed by hand in its Settings. For trying the others, `node tools/sim.js "language de"` has it start in German from the next time on, and `"language"` ends that.

The demo account is `matrixApi.login('http://192.168.80.1:8009', '@2c4e19f0:pingberry.online', 'demo password')`, and the invite code for signing up is BERRY-DEMO. `/demo/check` checks the keys of a sign-up. The remote control (`src/Driver.hpp`) and the insecure address are only in builds for the simulator. The pictures in `branding/screenshots` were made this way.

## Where things are

| | |
|---|---|
| `assets/main.qml` | Nearly the whole user interface |
| `assets/EmojiPanel.qml`, `assets/EmojiGrid.qml` | Emoji below the message box, and on pages of their own |
| `assets/MessageList.qml`, `assets/MessageRows.js` | The messages of a chat: a `ListView`, what is in it, and what changes in it |
| `assets/MessageItem.qml` | How one message looks, and its menu |
| `assets/MessagePreview.qml` | The messages on the page of the chat theme, a copy of the look of the real ones |
| `src/MatrixApi` | Everything that talks to the server |
| `src/OlmManager`, `src/BackupCrypto`, `src/SasVerification` | Encryption, key backup, comparing emoji |
| `src/KeyStore` | The key of each account, which locks its login and encryption keys |
| `src/Database`, `src/AccountFiles` | What is stored, and where for each account |
| `src/Pin.hpp` | PINs as names on pingberry.online, and where to sign up there |
| `src/PhoneBook` | The phone's own contacts |
| `src/CallLink` | The connection of a voice call: finding a way (ICE), the handshake (DTLS) and encrypted sound (SRTP). Without Qt, so that it can be tested on a PC |
| `src/VideoReceive`, `src/VideoWindow` | The other side's video in a call: decoding on a thread of its own, and showing it on a Screen window under the call page |
| `src/VideoSend` | Our camera in a call: the front camera and its hardware encoder, H.264 of 640x480 |
| `src/RoomCall` | Calls as Element Call makes them, the Matrix side: who is in them, the way into the server, and the keys |
| `src/CallRoom` | The same, sound and video: the connection to a LiveKit server |
| `src/FrameKeys`, `src/LockedPicture` | Encrypt the sound and the video for the others in such a call |
| `src/CallKeys` | During a call: the green and red keys, a headset's button, the sensor at the ear, and normal phone calls |
| `src/Call`, `src/CallSound.hpp` | A voice call with one person: setting it up through Matrix (`m.call.*`), the microphone and the speaker |
| `tools/call-test` | A page that calls and answers in a browser, a test of `CallLink` against Edge, and a small TURN server for trying a relay on one PC |
| `service/` | The background program that receives messages while the app is closed. It uses most of `src/` |
| `src/Turn` | Makes sure that the app and the background program never use the accounts at the same time |
| `src/ServiceLink` | The app's side of it: starts it and stays connected |
| `src/HubTab`, `src/Notifier` | The Hub and notifications |
| `src/OtherAccounts` | Receiving for the accounts that are not in use |
| `branding/make-welcome.js` | The pictures of the welcome pages |
| `branding/make-splash.sh` | The picture shown while the app starts |
| `tests/` | Tests of the core, for `tools/test-linux.sh`. In `tests/room/`, those of calls through a server |
| `tools/` | Scripts for the emoji font, for checking the QML, for the simulator and for extracting translations |
| `translations/` | The `.ts` files per language and the Makefile that compiles them into `assets/translations/` |
| `branding/` | Icon drawings and the scripts for the chat themes, message cards, small icons and the sound of a call |
| `libs/`, `include/` | libolm, Opus and Ogg, compiled for the phone |

What cost time to find out about BlackBerry 10 is in [Good to know](GOOD-TO-KNOW.md#things-that-cost-time-to-find-out).

## License

Copyright (C) 2026 Bigfoot Creations. Pingberry is free software under the GNU General Public License, version 3. See `LICENSE`. The app shows that text and those of the parts below under Help and about, from `assets/licenses/licenses.txt`. When a part is added, add its license there.

### Parts made by others

libolm (Apache 2.0), h264swdec from Android (Apache 2.0), libvpx (BSD), Opus, Ogg and opusfile (BSD), Noto Color Emoji (SIL Open Font License 1.1), Twemoji (CC BY 4.0; for both see `assets/emoji/LICENSE.txt`), Mozilla's root certificates (MPL 2.0).

## Thanks

- To [JBraddockm](https://github.com/JBraddockm), the maker of [Trellis](https://github.com/JBraddockm/trellis), which brings TLS 1.3 to BlackBerry 10. On a phone where Trellis is active, Pingberry's connections use it too.
- To [Oleksandr (bb10root)](https://github.com/bb10root), for making [Autoroot V4](https://bb10.root.sx/blog/autoroot-v4), the root for BlackBerry 10. Without it there would be no Pingberry: apps can't be signed for BlackBerry 10 any more, and only a rooted phone takes unsigned ones. Trellis needs root too.
- To [EdwinTriton](https://github.com/EdwinTriton), for reporting that avatars didn't load, that direct chats were named "Alex and 1 other", and that some emoji didn't show on BlackBerry 10. Those reports led to the Beeper bot fix and to joined emoji being drawn as pictures.
