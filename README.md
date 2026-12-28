<p align="center"><img src="docs/images/banner.jpg" alt="Swiscord: voice, chat and game streaming, right on the console"></p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-Switch-FF3836" alt="Platform: Switch">
  <img src="https://img.shields.io/badge/needs-Atmosph%C3%A8re-2b2d31" alt="Needs Atmosphère">
  <img src="https://img.shields.io/badge/languages-12-2b2d31" alt="12 languages">
  <img src="https://img.shields.io/badge/license-GPL--3.0-2b2d31" alt="GPL-3.0 license">
</p>

<p align="center">
  <b>English</b> · <a href="README.it.md">Italiano</a><br>
  <a href="#what-it-does">What it does</a> ·
  <a href="#install">Install</a> ·
  <a href="#how-to-use-it">How to use it</a> ·
  <a href="#questions-and-answers">Questions</a> ·
  <a href="#if-something-does-not-work">Problems</a> ·
  <a href="#for-developers">Developers</a> ·
  <a href="CHANGELOG.md">What is new</a>
</p>

<p align="center">
  <a href="https://dsc.gg/swiscord"><img src="https://img.shields.io/badge/Discord-Join%20the%20Swiscord%20server-FF3836?style=for-the-badge&logo=discord&logoColor=white" alt="Join the Swiscord server on Discord"></a>
</p>

<p align="center">
  <a href="https://dsc.gg/chillinroom"><img src="https://img.shields.io/badge/Discord-Chillin%27%20Room-5865F2" alt="Discord: Chillin' Room"></a>
  <a href="https://ko-fi.com/francy02"><img src="https://img.shields.io/badge/Support%20me%20on%20Ko--fi-72a4f2" alt="Support me on Ko-fi"></a>
</p>

**Swiscord is an unofficial Discord client for a Nintendo Switch with custom
firmware.** Talk with your friends, read and write messages, and show them the
game you are playing. The console does everything by itself: no computer, no
capture card, no phone next to you.

> [!WARNING]
> **Discord does not allow unofficial clients on personal accounts.** The account
> you use here can be limited or closed. Make a second account for the console,
> and do not use one you care about.

> [!IMPORTANT]
> **[Join the Swiscord server](https://dsc.gg/swiscord): the project grows thanks to the people in it.**
> I have only one console, a Switch Lite. How Swiscord goes on the others, what breaks and what
> to make next, I can only learn from you. Get help, say how it goes on your console, report a
> problem, propose an idea: even one message makes the next version better.

## Screenshots

| A call, over the game | Volume of each person | Chat, with its own keyboard |
|:---:|:---:|:---:|
| ![The panel during a call](docs/images/panel-live.png) | ![The volume of a person](docs/images/panel-volume.png) | ![Writing a message](docs/images/panel-keyboard.png) |

| Somebody calls you | Pictures in the chat | Search and send a GIF |
|:---:|:---:|:---:|
| ![An incoming call](docs/images/panel-ringing.png) | ![A picture in a text channel](docs/images/panel-pictures.png) | ![Choosing a GIF](docs/images/panel-gifs.png) |

| The full-screen app: a call | The full-screen app: chat |
|:---:|:---:|
| ![Four people in a call](docs/images/app-call.png) | ![A text channel](docs/images/app-chat.png) |

<p align="center"><sub>Names, messages, pictures and the game are made up.</sub></p>

## What it does

- **Voice channels.** Listen and talk while you play, with a volume for each
  person that the console remembers. Calls are end-to-end encrypted, as in
  Discord's own app.
- **Private calls.** Call a friend or a group, and answer when they call you: it
  keeps ringing over the game, with the name and the picture of who is calling,
  until you answer or decline in the panel.
- **Game streaming (Go Live).** Your friends watch the game you are playing, with
  its sound, in 720p at 30 frames per second.
- **Chat.** Text channels and direct messages, with the pictures that people send and
  the red number on the channels where somebody mentioned you. Up and down choose a
  picture, **A** makes it as large as the screen; the right stick scrolls. Videos and
  GIFs stand still.
- **Send your screenshots.** The button beside the box where you write opens the album
  of the console: choose one, check it, send it. What you had written goes with it.
- **Send a GIF.** The button after it shows the popular ones and searches for others, the
  same that you find in Discord. They stand still here, and move for everybody else.
- **Notices over the game.** Who joined your call, who mentioned you, who wrote to
  you, with their picture. While Swiscord is open you only hear the sound.
- **A panel over the game.** It slides in from the left with a combination of
  buttons, and the game does not close.
- **It starts with the console.** Sign in once: from then on it connects by itself,
  and it comes back by itself when the network drops.
- **It speaks your language.** English, Italian, French, German, Spanish,
  Portuguese, Dutch, Russian, Japanese, Korean and Chinese (simplified and
  traditional): the one of the console.

## What you need

| What | Good to know |
|---|---|
| **Console** | A Nintendo Switch that already runs [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere). This guide does not explain how to modify a console. |
| **Ultrahand** | [Ultrahand](https://github.com/ppkantorski/Ultrahand-Overlay) shows the panel and the notices over the game. Without it you only have the button on the HOME menu. |
| **Account** | A second Discord account, better if it is signed in on your phone: it makes signing in much easier. |
| **Microphone** | To talk, a headset with a microphone. The console has none of its own. Listening works with the speakers too. |

It was tested on a **Switch Lite with firmware 23.5.0 and Atmosphère 1.12.2**. Other
models should work, but nobody has tried them yet. If you have a V1, a V2 or an OLED,
[tell us how it goes on the server](https://dsc.gg/swiscord): it takes a minute, and it helps everybody who has
the same console.

> [!WARNING]
> **You need firmware 23.0.0 or newer and Atmosphère 1.12.1 or newer.** On firmware 20, 21
> and 22 there is too little memory for programs like this one. Since version 1.2.0 Swiscord
> looks first, and if there is not enough the console starts without it. Version 1.1.0
> stopped the console instead: [here is how to start it again](#if-something-does-not-work).

## Install

1. Download `swiscord-<version>.zip` from the [latest release](../../releases/latest).
2. Turn the console off and connect its microSD card to the computer.
3. Copy the folders `atmosphere`, `config` and `switch` of the zip to the root of
   the card. If the computer asks, **merge** the folders: nothing of yours is lost.
4. Put the card back and turn the console on.

<details>
<summary>What the zip contains</summary>

```text
atmosphere/contents/5600000000000000/   what starts it with the console
atmosphere/contents/5600000000000001/   the part that works in the background
switch/.overlays/swiscord.ovl           the panel over the game
config/swiscord/licenses/               the licenses
config/ultrahand/assets/                the icon of the notices
optional-home-button/                   the full-screen app, behind the eShop button
```

</details>

### Sign in with the phone

<img align="right" width="230" src="docs/images/panel-sign-in.png" alt="The QR code in the panel">

1. On the phone, open Discord **with the account you want on the console**.
2. On the console, open Ultrahand and choose **Swiscord**. A QR code appears.
3. On the phone, go to the settings of Discord, choose **Scan QR Code** and point at
   the console.
4. Confirm on the phone. Done: the console remembers you.

The [full-screen app](#optional-the-full-screen-app-on-the-home-menu) shows the same
code, next to e-mail and password. With those, Discord often asks for a captcha that the
console cannot show: the QR code is the easy way.

> [!IMPORTANT]
> Confirm only a code that is on **your own** console. Whoever shows you a code and
> asks you to scan it wants your account.

<br clear="right">

### Open it with a combination of buttons

In Ultrahand, move to **Swiscord**, press **Y** to open its settings and choose a key
combo, for example **ZL + ZR + Up**. From then on the panel opens straight away in any
game.

### Optional: the full-screen app, on the HOME menu

Copy the content of the `optional-home-button` folder to the root of the card as well.
The **eShop** button then opens Swiscord, on the whole screen, *instead of* the eShop. To go back, delete the
folder `/atmosphere/contents/0100000000001042` and restart.

## How to use it

Everything also works with the touch screen.

| Button | Where | What it does |
|:---:|---|---|
| **A** | everywhere | Choose, join a channel, open a chat |
| **B** | everywhere | Go back; closes the panel |
| **+** | everywhere | Close the app or the panel. The call goes on |
| **Y** | everywhere | Microphone on and off |
| **X** | on a person | Their volume, from 0% to 200% |
| **X** | in a chat | Write |
| **L / R** | channels | Previous and next server |
| **L / R**, right stick | chat | Scroll |
| **A** | chat, on a picture | Enlarge it. Again: closer. **L / R**: the other pictures |
| **←**, then **A** | chat, on the box where you write | Search for a GIF. **X** writes the words, **A** sends it at once |
| **←** twice, then **A** | chat, on the box where you write | Send a screenshot of the console |
| **−** | when somebody calls you | Answer |
| **−** | in a call | Hang up. During a stream, press it twice |
| **−** | in a direct message | Call: it asks first, then it rings on the other side |

On the keyboard of the panel: **+** sends or searches, **Y** deletes, **X** is the space, **L** makes
capital letters and **R** shows numbers and symbols.

### Private calls

Open a direct message and choose the phone at the top. When somebody calls you, a notice
appears over the game: open Swiscord and choose **Answer** or **Decline**. Calls reach
the account that is signed in on the console. Discord may refuse a call to somebody who is
not your friend.

### Stream a game

1. Join a voice channel or a private call.
2. Choose **Stream the game**.
3. Close the panel and play. Your friends click on your name to watch.

The stream pauses by itself when you go to the HOME menu, and goes on when you are
back in the game. Some games do not allow the console to record them: those cannot be
streamed.

### Settings

The gear at the bottom opens them, in the panel and in the app: volume of the others,
volume and sensitivity of the microphone, notices, sounds. You can also hide the text
channels of the servers, if you only want voice; direct messages always stay.

## Questions and answers

<details>
<summary><b>Can my Discord account be banned?</b></summary>

Yes, it can happen. Discord does not allow programs like this one with a personal
account, and there is no way to make it safe. Use a second account.

Discord does allow **bots**, and Swiscord also accepts the token of one: in the
full-screen app, write `Bot ` and then the token in the first box, and leave the
password empty. But a bot cannot stream, and this way has been tested much less.
</details>

<details>
<summary><b>Can my console be banned?</b></summary>

Any custom firmware carries that risk, with or without Swiscord. Swiscord never
talks to Nintendo's servers, but it cannot protect you either.
</details>

<details>
<summary><b>Does it slow the games down?</b></summary>

It uses the part of the processor that the console keeps for the system, and the
video encoder that already records your clips. Voice and chat should not be felt. While
you stream a very heavy game, the picture that your friends see can stutter a little.
</details>

<details>
<summary><b>Does it work with SysDVR?</b></summary>

Both use the recorder of the console, and there is only one. If SysDVR is
running, Swiscord stops it when a stream starts and starts it again when the stream
ends. If you do not have it, or it is off, nothing changes.
</details>

<details>
<summary><b>Can I watch the streams or the cameras of the others?</b></summary>

No, only listen to them. You see who is streaming.
</details>

<details>
<summary><b>Does it work on Switch 2?</b></summary>

No.
</details>

<details>
<summary><b>How do I sign out if I no longer have the console?</b></summary>

In Discord, on the phone or on the computer, go to the settings, open **Devices** and
sign that device out. Changing the password works too.
</details>

## If something does not work

| What you see | What to do |
|---|---|
| The console stops while it starts, with an error on `0100000000000008` | It happens with version 1.1.0, when there is not enough memory. Turn the console off, delete the folder `/atmosphere/contents/5600000000000000` from the microSD card and turn it on again. Then check the versions in [What you need](#what-you-need). |
| The console starts, but Swiscord does not | Open `/config/swiscord/swiscord-sys.txt` on the card. If the last line says *Not started*, there was not enough memory: check the versions in [What you need](#what-you-need), and turn off the other programs that work in the background. |
| *Discord does not let you call this person* | Discord refuses calls to some people who are not your friends. Add them as a friend and try again. |
| *The background service does not answer* | Restart the console. If it stays, copy **all** the files of the zip again: the three parts must have the same version. |
| Swiscord is not in Ultrahand | Check that `/switch/.overlays/swiscord.ovl` is on the card. |
| The QR code does not appear | Check the Internet connection of the console, and that its date and time are right. |
| *Discord asks for a captcha* | Wait some time and try the QR code again. |
| The others do not hear you | You need a headset with a microphone. In the settings, look at the bar of **Microphone sensitivity** while you talk: if it does not turn green, move it to the left. |
| No notices over the game | They must be on both in the settings of Swiscord and in those of Ultrahand. |
| *You need the "Video" permission* | Ask who runs the server to give you that permission in the channel. |

Still stuck? Ask in **#help** on the [Swiscord server](https://dsc.gg/swiscord), or open an [issue](../../issues).
Tell us the model of the console, the version of its firmware and of Atmosphère, and what you
were doing. The logs are in
`/config/swiscord` (`swiscord-sys.txt` is the important one). They contain no messages and
no passwords, but they do contain the names of your servers and channels: read them
before you post them. **Never post `swiscord.ini`.**

## Update and remove

**Update:** copy **all** the new files over the old ones, as when you installed it, with
`optional-home-button` too if you use it, and restart. Your account and your settings stay.
What changes in each version: [CHANGELOG.md](CHANGELOG.md).

**Remove:** sign out from the settings, then delete these from the card and restart:

```text
/atmosphere/contents/5600000000000000
/atmosphere/contents/5600000000000001
/atmosphere/contents/0100000000001042     (only if you added the HOME button)
/config/swiscord
/config/ultrahand/assets/notifications/swiscord.rgba
/switch/.overlays/swiscord.ovl
```

## Your data

Swiscord talks only to Discord, and collects nothing. The one exception are the previews of
the GIFs, while you choose one: the words go to Discord, the small pictures come from Klipy,
the service that Discord uses for them. The screenshots that you choose to send go to the
storage of Discord, as in its own app, without the notes that the console puts inside them.

What it keeps is on your card, in `/config/swiscord`: your settings, the volumes, the logs
and the **access token** of the account, in `swiscord.ini`. Whoever has that file can use
your account: do not share it and do not copy it around. Signing out deletes the token.

Tell people before you stream their voices, and stream only what you are allowed to.

## For developers

<details>
<summary><b>Build it</b></summary>

With [devkitPro](https://devkitpro.org/wiki/Getting_Started) installed:

```bash
dkp-pacman -S switch-dev switch-mbedtls switch-opus switch-libsodium switch-libpng switch-zlib
cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/switch-toolchain.cmake
cmake --build build --parallel
python3 tools/package.py      # build/swiscord-<version>.zip
```

The first build downloads the encryption libraries (fixed versions, checked with their
SHA-256) and takes about ten minutes. It also needs `perl` and `make`.
</details>

<details>
<summary><b>Run the tests</b></summary>

They run on the computer, with `g++`, zlib, OpenSSL 3, Python and Pillow:

```bash
python3 tests/run.py              # all of them
python3 tests/run.py chat panel   # only these
```
</details>

<details>
<summary><b>Translate it, or correct a translation</b></summary>

The texts are in [languages](languages), one file for each language. Change the right
side, then run `python3 tools/languages.py`. To add a language, copy one of the files and
translate it.
</details>

<details>
<summary><b>Change the sounds</b></summary>

Put a 16-bit PCM file in `/config/swiscord/sounds`, with one of these names: `join.wav`,
`leave.wav`, `mention.wav`, `mute.wav`, `unmute.wav`, `deafen.wav`, `undeafen.wav`,
`stream_on.wav`, `stream_off.wav`, `ring.wav` (somebody is calling you), `calling.wav`
(you are calling).
</details>

How it works inside: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Community and support

**The [Swiscord server](https://dsc.gg/swiscord) is the heart of the project.** One person with one console cannot
know everything: what gets fixed and what comes next depends on what the people who use Swiscord
tell me. Even if everything works for you, come in and say so. There you can:

- **get help**, at any hour: a bot knows the guide, and people answer the rest;
- **say how it goes on your console**, so that who has the same one knows it;
- **report a problem**, with a form that asks all that is needed;
- **propose an idea**, and vote those of the others;
- **try the new versions first**, and hear when one is out.

You can also help like this:

- **Share it** with a friend who plays on a console like yours, or leave a star here on GitHub.
- **[Chillin' Room](https://dsc.gg/chillinroom)** is my own Discord server, for everything else: come and say hello.
- Swiscord is free. If you like it, you can [support me on Ko-fi](https://ko-fi.com/francy02): it unlocks nothing,
  but it helps.

## Legal

- Swiscord is **not affiliated with, endorsed by or connected to Discord Inc. or
  Nintendo Co., Ltd.** Their names are used only to say what the software works with. All
  trademarks belong to their owners.
- It contains no code, keys, firmware or games of Nintendo, and it does not help to
  obtain them.
- Custom firmware can void the warranty of the console. You use everything here at your
  own risk, with no warranty of any kind.

### License

Copyright (C) 2026 Francy02. Swiscord is free software under the
[GNU General Public License, version 3](LICENSE): you can use it, change it and share it.
If you share a version of yours, share its source code too, under the same license.

What the project includes or links keeps its own license:
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
