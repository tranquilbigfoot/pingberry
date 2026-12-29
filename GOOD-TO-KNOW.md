# Good to know

About [Pingberry](README.md): first for everyone who uses it, then for those who work on the code.

## Before you install it

- **After the phone was restarted**, messages only arrive once the app was opened. While it is closed, a call only shows in the Hub, and the phone doesn't ring.
- Messages are stored on the phone without encryption. Protect the phone with a password.
- Servers that only allow logging in through a browser don't work yet.
- Calls are with one person, in the older way of Matrix. The other device can see your internet address during a call.
- Nobody independent has reviewed the security of this app.
- Found a security problem? Please report it privately, with "Report a vulnerability" on this project's Security page on GitHub, and not as a public issue.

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
