# Roadmap

Ideas for Pingberry. The order within a part is a suggestion, not a promise. Sizes are rough: small is one build, medium two or three, large more.

## First

| What | Why | Size |
|---|---|---|
| **Speed check** | The debug log has lines with "Timing" for switching accounts, large syncs, the room list and opening a chat. Improve what they show to be slowest, and look at starting the app and scrolling a long chat. | Medium |

## Chats

- **Pronouns and time zones in profiles** (build 171, both zone names since 173, chat details since 174): read-only, in the profile view and in a direct chat's details, from the extended profile fields `io.fsky.nyx.pronouns` and `m.tz` (stable since Matrix 1.16) or the older `us.cloke.msc4175.tz`. The local time comes from a generated table of the IANA database (`tools/make-timezones.js`, covers 2025-2045), as BB10's Qt 4 has no time zone database. Setting one's own is not built. Small.
- **Verify other people** by comparing emoji. The comparison is done, but with other people it runs through the chat. Medium.
- **Threads:** a list of all threads of a chat. Unread counts for each thread. More than the newest 100 replies. Medium.
- **Share a photo or file with other apps**, and from other apps into a chat. Medium.
- **Search** without a difference between letters with and without accents, and in all chats at once. Small to medium.
- **PING!!!** with a sound while the app is on screen. Small.
- **Polls, stickers and locations** are not shown properly yet. Medium.
- **Ask our other devices for missing keys**, to unlock messages that this phone has no key for. Only accept answers to our own questions, from devices that were proven on this phone. Medium.

## Rooms and spaces

- **Manage rooms:** change a room's name, topic and picture, remove or ban people, and make them moderators or admins. Medium.
- **Show who made a room** in the newest kind of rooms, where they are above the admins and not in the list of powers. Small.
- **Ask to join** rooms that work that way. For now they say that they need an invite. Small.
- **Create and edit spaces**, and show more than about 500 rooms of one. Medium.

## Photos, videos and files

- **HEVC (H.265) videos** play without a picture, as the phone has no decoder for them. First a note on such videos that says so. Small. Then a test build that measures how fast a decoder of our own, such as FFmpeg, runs on the phone, to decide between showing some still pictures and a player in the app. 720p may work, 1080p will probably stutter. Large.
- **Take the location out of videos** too, as for photos. Medium.
- **Files above 64 MB**, by reading them in parts instead of keeping them in memory. Medium.
- **Make videos smaller** before sending. The phone has no ready-made function for it. Large.
- **Play videos in the chat** instead of in the phone's player. Medium.
- **Previews** for videos that were received before build 88. Small.

## Accounts and login

- **Log in through the browser**, for servers that don't take a password. Medium.
- **See one's devices**, name them and log them out. Small.
- **Set up recovery on the phone**, with a new recovery key. For now this needs another app. Medium.
- **Verify by QR code**, next to comparing emoji. Medium.

## Look and phone

- **A page with news**, such as new names, pictures and status messages. Medium.
- **Languages:** the translations are drafts and need people who speak them to read them, Vietnamese most of all. Times are always 12-hour with AM and PM, also where 24 hours are usual. Small.
- **Both date and time in the way the phone is set.** Times are always shown with AM and PM. Small.

## Project

- **Remove leftovers** of the old `MatrixClientService` from the debug parts of `bar-descriptor.xml`.
- **Split up `main.qml` and `MatrixApi.cpp`.** They have about 9,800 and 10,000 lines, which makes changes slower and riskier.

## Tried, and why not

- **Messages while the app is closed.** A background program worked (commit `f42ddd1`), but its notifications only arrived while the app was minimised.
- **An entry in the phone's Settings, Accounts.** The phone doesn't show ours.
- **Changing the color of the app's icon.** BB10 sets it when the app is installed.
