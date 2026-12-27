# How Swiscord works

| Folder | What it is |
|---|---|
| `sysmodule/` | Background module, program `5600000000000001`: connection, voice, stream, chat, notices. `starter.cpp`, program `5600000000000000`, starts it with the console. |
| `overlay/` | Panel over the game, 448x640, opened by Ultrahand. |
| `app/` | Full-screen app, the applet behind the eShop button (`swiscord_home.nsp`). |
| `ui/` | The interface. `view` knows nothing about the console, so tests can draw it on a computer. |
| `core/` | Discord: gateway, voice, encryption, video and audio of the game, settings. |
| `common/` | What the programs say to each other (service `swiscord`), languages, logs. |
| `languages/` | The translations. |
| `third_party/` | Libraries. `dave/` downloads and builds the encryption ones. |

The app and the panel only show things: everything they need comes from the
module through `include/common/ipc_structures.hpp`. **When it changes, the three
programs must be updated together.**

## The module

- Less than 5 MB of program and stack, plus the heap: 4 MB at the start, then 2 MB at
  a time when it is needed, up to 12 (`module_memory.cpp`). A call takes 3.3 MB of it. All on processor 3. Every
  minute the log says how much was needed, if it is more than before. No whole
  gateway message is ever kept in memory: it is unpacked and read piece by piece.
  The limits are in `memory_limits.hpp`.
- Atmosphère stops the console when a program that starts with it finds no memory,
  and what is left for programs like ours changes with the firmware: 40 MB up to
  19.x, 14 on 20.x, 7 on 21.x and 22.x, 40 again on 23.x since Atmosphère 1.12.1. So
  only the starter, which is tiny, is in that list: it waits for the end of the list,
  looks at the free memory and then starts the module. If there is not enough, it
  writes it in the log and the console goes on without Swiscord.
- One lock (`client_mutex`) protects the client; the main loop takes it every
  20 ms. Network requests of chat and pictures are made without it.
- Thread priorities (lower goes first): voice and stream `0x28`-`0x2D`, panel
  `0x2E`, chat and notices `0x2F`, pictures `0x30`.
- The card is slow and the game reads it too. Lines of the log wait in memory and
  the chat thread writes them together every ten seconds (`logger.cpp`): after a
  sudden stop the last ones can be missing, after a crash they are there. Gateway
  events are unpacked in memory; only those over 32 KB go through a file.
- It connects as soon as there is network and an account. After a drop it waits
  longer and longer; when Discord refuses the account (4004) it stops.
- Signing in with the phone (`phone_sign_in.cpp`) is the QR code of Discord's own
  programs: new RSA keys for each code, the link holds the hash of the public one,
  and the token arrives closed with it. It runs in the chat thread, only while the
  app or the panel ask for the code (every 250 ms), and stops four seconds after.
- Hidden text channels are those of the servers: no channels, counters or
  notices for them. Direct messages are always there.
- It writes how busy its processor is to the log every ten seconds of stream.

## Voice and stream

- Voice gateway v8, `aead_xchacha20_poly1305_rtpsize`, DAVE end-to-end
  encryption. No packet leaves before the session is described and its key is
  ready, or the server answers 4006.
- In an empty channel there is nobody to make a key with, and Discord says
  nothing more: after a second and a half we are in all the same, and nothing is
  sent until somebody comes.
- The thread that receives packets never touches the WebSocket: it leaves the
  messages to the main loop.
- Go Live takes H.264 already made by the game recorder of the console
  (`grc:d`), so it costs the game nothing. Video goes out as RFC 6184 packets;
  lost ones are sent again when asked.
- A private call is a voice channel without a server: the ID of the channel takes
  its place everywhere (`swiscord_calls.cpp`). Entering is what creates it; only
  then can the phones ring. The requests that ring, decline or ask whether a phone
  can ring wait in `private_calls.hpp` and leave from the chat thread, so voice
  never waits for them. A call that ended while the network was away is not
  started again.
- Discord does not always say that our phone rings: `ringing` may stay empty for the
  whole call. Then the message "started a call" is enough, as long as somebody is
  inside and we are not (`PrivateCalls::assume`).
- A notice of Ultrahand cannot be taken back once it is on the screen, so the one of
  a call lasts 8 seconds and is written again while it rings.
- The recorder gives each picture to one program only. `recorder_loan.hpp` stops
  SysDVR for the time of the stream.
- Released audio buffers must be collected before the output is opened again, or
  the system answers `0x101`.

- AES-GCM, which every picture and sound of the stream goes through twice, uses
  the instructions of the processor (`aes_gcm.hpp`), much faster than the
  portable one. It checks itself against OpenSSL first, and leaves the work to
  OpenSSL if they disagree.
- The sound of the game is read by one thread and sent by another: a slow network
  never makes the first one lose something.

## The panel

`canvas_soft` keeps what was drawn in the last picture and paints again only the
32x32 squares that changed, 7% of them on average: the panel, the game and the
stream share the same processor. During a call the panel also gives way to voice
and draws at most 30 pictures a second.

The panel has 4 MB for everything, so the pictures of the messages follow a few
rules, checked by `tests/test_pictures.py`:

- The module only says how large a picture is. Its address is asked when it goes
  on screen, and only Discord's own servers are contacted. The GIFs below are the
  only exception.
- Discord makes it as small as it is drawn, as a JPEG of 5 to 20 KB. `jpeg.cpp`
  opens it straight into 16 bits per pixel, without copies in between: the usual
  library would take 260 KB of the 540 that are free.
- One at a time. What only passes by while scrolling is not downloaded.
- The panel borrows 2 MB more from the console while it is open and gives them
  back when it closes (`Console::more_memory`). Icons and pictures together never
  take more than 1536 KB, or 480 KB when there was nothing to borrow: what went
  out of sight first leaves first. The module keeps the small files, in memory
  only, so going back up does not use the network.
- The place of a picture is made before it comes: next to those that went out of sight
  there may be no memory to open it. When all is on screen, it is not even asked.
- A picture that finds no memory is given up and asked again a moment later.
- Connections have memory of their own, 104 KB in the panel: icons and pictures come
  from different servers, and one that was just closed keeps its part for a moment.
  When there is none left, those kept for later are closed and it tries again.

## The screenshots

The module reads the album, app and panel only show it (`album.hpp`, checked by
`tests/test_album.py`):

- 48 names at a time, one day after the other: nothing of the album stays in memory.
- What is on screen are the small copies that the console keeps inside each file,
  read alone, a few KB each.
- To send one, Discord is asked where to put it, the file goes there in pieces of
  16 KB (`DiscordSession::setFile`), and a message says what it is called. During a
  stream it goes slowly, 270 KB a second at most.
- The notes of the console, with the time, the game and a signature, stay here: only
  the picture leaves.
- A name coming from outside is checked letter by letter before a path is made of it.

## The GIFs

The module asks Discord, which asks Klipy (`gif_search.hpp`, checked by
`tests/test_gif_search.py`). To send one is to write its address, as in Discord's
own app:

- One request for each search, when the words are finished, and one for the popular
  ones: never while somebody types. When Discord says that they are too many, it
  waits as long as it was told.
- Each search has a number, and the answer says whose it is: app and panel can be open
  together without taking the GIFs of each other.
- A GIF weighs 330 KB, its first picture 21. Those of Klipy are interlaced: one line
  in eight first, then those between. So only the first 24 KB are downloaded, and
  `gif.cpp` opens them and makes the missing lines, if any, from those around them
  (`tests/test_gif.py`).
- Both addresses are checked: `https`, Klipy or Tenor, nothing else.

## The buttons

While the panel is open the game does not get the buttons. Whatever happens to it,
they must go back: the module knows who holds them (`panel_guard.hpp`), returns
them when that program disappears, and starts the loader of the overlays again if
it is gone. When the panel closes they go back as soon as it is out of the screen,
also if a download is still stopping.

## Languages

Texts are written in English in the code, inside `tr("...")`. The translations
are in `languages/*.json`; `tools/languages.py` finds the texts in the code, tells
which ones are missing and makes `include/common/language_table.inc`. Run it after
changing any text. `tests/test_languages.py` draws the screens in every language
and finds what does not fit.

## Notices

A notice is a file in `/config/ultrahand/notifications/`: Ultrahand shows it and
deletes it. While the app or the panel is open there are no notices, only sounds:
the module knows it because both ask for news four times per second. Sounds are
generated by `sound_board.hpp`, and start when the file is written, so after the
picture of the person has arrived.

A message or a screenshot of ours that does not leave goes back in the box, with the
reason. When its chat is not on screen any more, a notice says it.

Ultrahand always writes the time like 4:42 PM. Where people write 16:42 we ask it
not to, and the time is in the title.

## Things worth knowing

- Without the `time` service every certificate looks not valid yet. Without
  `csrng`, mbedtls goes on in silence with predictable numbers: always check it.
- The HOME applet must not close by itself: the HOME menu waits for the answer of
  the eShop and crashes (2162-0002). It presses the HOME button instead.
- `json_wrapper.h` comes before any rapidjson header: it sets its options.
- C++ code needs its unwind tables: the DAVE libraries throw exceptions.
- Never write tokens, passwords, keys or the text of chats to the logs.
