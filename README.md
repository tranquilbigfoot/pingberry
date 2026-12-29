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

You need a phone with BlackBerry 10.3.1 or later. It was tried on a Q20 (Classic), and in the simulator with a full touch screen like that of the Z10. The app is not signed, so the phone has to accept unsigned apps.

1. Get the newest `.bar` file from the Releases of this project, and only from there.
2. Install it on the phone. A newer build installs over the old one and keeps your accounts.
3. Open Pingberry, and log in with a Matrix account that has a password. If someone gave you an invite code, you can get a Pingberry PIN instead: the PIN of your phone becomes your address on pingberry.online.
4. For your older encrypted messages, enter your recovery key or compare emoji with another device.

Good to know:

- **After the phone was restarted**, messages only arrive once the app was opened. While it is closed, a call only shows in the Hub, and the phone doesn't ring.
- Messages are stored on the phone without encryption. Protect the phone with a password.
- Servers that only allow logging in through a browser don't work yet.
- Calls are with one person, in the older way of Matrix. The other device can see your internet address during a call.
- Nobody independent has reviewed the security of this app.
- Found a security problem? Please report it privately, with "Report a vulnerability" on this project's Security page on GitHub, and not as a public issue.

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

## Things that cost time to find out

- **The app's ID stays `com.bigfoot.pingberry`.** The phone takes another ID for another app, without the accounts and keys of this one. It was another one up to build 204. The name of the author makes no difference.
- **QML:** `main.qml` imports `bb.cascades 1.0`. A type or property from a later version stops the whole interface from loading. So does a type that only exists for C++, such as `ContactPicker`, though the headers don't say so. `tools/check-qml.js` compares everything with the descriptions for QML in the SDK (`plugins.qmltypes`).
- **Translations in QML:** `qsTr()` in Qt 4.8 looks texts up under the file name without `.qml`. Under `main.qml`, nothing is found, and nothing says so: the C++ texts are translated and the pages stay English.
- **The phone's language** comes from `LocaleHandler` with `LocaleType::Messages`. `QLocale::system()` is the region, a setting of its own that stays the same when the language is changed.
- **Translated texts must not be compared** with English ones, as in `call->state() == "Missed call"`. Use `Call::tr("Missed call")`, or better a state of its own.
- **Signatures:** in Qt, `map["key"]` on a `QVariantMap` that isn't const adds the key if it is missing. If the map is checked against a signature afterwards, that fails. Use a const map or `value()`.
- **libolm:** its internal `crypto.h` names two arguments of the HKDF function in the wrong order. The real order is salt, then info.
- **Our own devices:** the server can't be trusted to say which ones are verified, as it could send signing keys of its own. `MatrixApi::ownDeviceTrusted()` compares with what was proven on this phone, stored as `trusted:` in `sync_state`. Devices that don't match get no message keys.
- **Certificates:** BB10's OpenSSL can't shorten chains that are signed by more than one root. `assets/ca/cacert.pem` is Mozilla's list plus six retired roots that some servers still need, among them matrix.org (GlobalSign Root CA, until January 2028). Keep those when updating the list.
- **Programs without a screen** start with TLS 1.1 and 1.2 turned off, see `src/Tls.cpp`. With Trellis they get its OpenSSL and TLS 1.3. BB10's loader for apps with a screen has the phone's own loaded already, so `start/start.c` starts the app as a plain program. They need `_sys_run_headless` and `_sys_headless_nostop`, and `_sys_headless_xlarge` for more than 3 MB of memory: it is 30 MB with that. BB10 ends one that doesn't connect to the navigator within 6 seconds. Alerts of `bb::platform::Notification` only arrive while an app with a screen runs, so the service tells of messages through the Hub.
- **Two programs, one account:** using the encryption keys in both at once would break them. `src/Turn` is a lock on a file, which the system takes back when a program ends. The app has the service let go before it reads anything.
- **The Hub keeps its own copy of icons**, by file name, also after an update. A changed icon needs a new name.
- **The LED** doesn't blink for a `Notification` of the type `HubOff`. An item in our own tab does it, with `uds_inbox_item_data_set_notification_state()`, along with the sound and the preview.
- **The phone's Settings don't show our account** in the account list, although the Hub needs it to be there.
- **A picture from a video:** BB10 has no function for it. `src/VideoPreview` lets the phone's player show the video in a `ForeignWindowControl`, and `screen_read_window` may read that window.
- **The Credential Manager** (`sys/credential_*.h`, `libcredential.so.1`) also works for unsigned apps, but only its default store does: the "operational" and "startup" ones refuse to save with 0xFFFF. Entries survive updates and restarts, and can be read while the phone is locked. `credential_client_initialize()` with `SLOG2_CREATE_BUFFER` crashed the app; `STDIO` on a thread with a stack of 1 MB works. `credential_error_desc()` is in the headers but not in the library.
- **Speed:** every control in a list or chat takes noticeable time on the phone, also an invisible one. Make the rare ones only when they are needed, as `fill()` in `MessageItem.qml` does. A label with long text is slow to change, even in a closed sheet.
- **List items** only see `ListItemData` and, through `ListItem.view`, their list. They are used again for other rows, so whatever one row sets, the next has to set too. The type of an item can't change in place: remove the row and insert it again.
- **A list that starts at the bottom**, such as a chat: `StackListLayout` with `BottomToTop`, and the newest first in the model. It opens at the newest without scrolling, and older rows are added without moving the others.
- **Tapped rows** must not be removed from their container while the tap is handled. It crashes the app now and then.
- **HTML in labels:** not documented for all tags. The strings in `libbbcascades.so` show what it looks for, among them `strong`, `em`, `br`, and styles such as `font-family` and `text-decoration`.
- **Trackpad:** it moves between things that can be selected, such as list rows and buttons. A page made of plain containers with tap handlers doesn't scroll with it, so use a `ListView`.
- **Tapped controls scroll into view:** in a `ScrollView`, the page moves when one gets the focus. `focusAutoShow: FocusAutoShow.None` turns that off.
- **Buttons in the tab menu:** it only takes tabs. "Switch account" is one that goes back to the tab before, see `switchTapped()`.
- **Status messages** are in the profile (MSC4426, `org.matrix.msc4426.status`), as in Sable, and also sent with the online status for other apps. Servers don't tell when a profile changes.
- **Images with `sliceMargins`** (`.amd`) are cut off if the control is lower or narrower than the margins together, so give it a `minHeight`.
- **Calls:** the phone has OpenSSL 1.0.2g with DTLS 1.2, but the SDK's headers are from 1.0.1, so `CallLink` looks up `DTLS_method` while it runs. The sound device "voice" takes 16 kHz in pieces of 20 ms. BB10's browser knows WebRTC's functions, but couldn't make a connection.
- **Call audio routing:** the audio manager follows the active handle with the highest priority, and the type "voice" is the highest. A handle from `audio_manager_get_handle()` is active as long as it exists, also when nothing plays, so free it right after the sound. The ones for the ringback tone and the beep were kept once, and the speaker button stopped working for the voice in the call.
- **STUN message types** (RFC 5389): the class bits are inside the 16-bit type, not separate. A Send indication is `0x0016`, not `0x0006`; a Data indication is `0x0017`. The error code attribute has the class and the number in separate bytes, not as one 16-bit value. ChannelData (first byte `0x40` to `0x7F`) arrives on the same port as STUN and has to be told apart by its first two bits.
- **The green and red keys** of the Q20 arrive as `NAVIGATOR_SYSKEY_PRESS`. Without an answer that the app handles them, they open the phone or close the app.
- **The camera during a call:** it works next to the sound device "voice", if `camera_start_encode()` gets no callback for the sound. The size of an encoded picture is in `framedesc.compvid.bufsize`, not in `framesize`.
- **The camera's own preview:** with a window group and ID set, the camera makes a window that a `ForeignWindowControl` finds. It is hidden at first: the app has to set `SCREEN_PROPERTY_VISIBLE`, and the layer and the mirroring too, each time in `windowAttached`.
- **Video in a call changes its size:** a browser sends smaller pictures when it thinks the network is slow, and larger ones again later. The size has to be asked for with each new header (`H264SWDEC_HDRS_RDY_BUFF_NOT_EMPTY`). Kept from the start, it made the app read past the end of a picture and crash after some 40 pictures.
- **A camera that is turned off in a call** has to be announced, with `m.call.sdp_stream_metadata_changed`. Other apps go on showing the last picture otherwise. The name of the stream in it is that of `a=msid`. Element takes this as a sign that we also understand `m.call.negotiate`, which we don't: sharing a screen from there won't be seen after it.
- **Not for apps:** turning the screen off, writing to the phone's call history, showing calls in the phone app. Whether there is a phone call can be read from the audio manager, without a permission.
- **OpenSSL 1.0.2 on a PC,** for `tools/call-test`, needs `-fno-strict-aliasing -fwrapv`. Without them, today's compilers make it calculate wrongly on elliptic curves.
- **Emoji fonts** need bitmaps in the CBDT format. EmojiOne was left out: its last free version, 2.2.7, is from 2016, and the later JoyPixels may not be passed on.
- **Emoji:** a color font loaded with `FontFaceRule` works in a `Label`. Pictures inside HTML labels don't.

## License

Copyright (C) 2026 Bigfoot Creations. Pingberry is free software under the GNU General Public License, version 3. See `LICENSE`. The app shows that text and those of the parts below under Help and about, from `assets/licenses/licenses.txt`. When a part is added, add its license there.

### Parts made by others

libolm (Apache 2.0), h264swdec from Android (Apache 2.0), libvpx (BSD), Opus, Ogg and opusfile (BSD), Noto Color Emoji (SIL Open Font License 1.1), Twemoji (CC BY 4.0; for both see `assets/emoji/LICENSE.txt`), Mozilla's root certificates (MPL 2.0).
