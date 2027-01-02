<!-- Swiscord 1.2.0, guide 2 -->
# What Swiscord is
**What is Swiscord?**
An unofficial Discord client for a Nintendo Switch with custom firmware. You talk with your friends, read and write messages and stream the game you are playing, all from the console: no computer, no capture card, no phone.

**Is it free? Who makes it?**
It is free and open source (GPL-3.0), made by Francy02. It is not made by, or connected to, Discord or Nintendo. If you like it you can [support it on Ko-fi](https://ko-fi.com/francy02): it unlocks nothing, but it helps.

**Where do I download it?**
Only from [GitHub](https://github.com/Francy02/Swiscord/releases/latest). Do not trust copies from other places.

**Which languages does it speak?**
English, Italian, French, German, Spanish, Portuguese, Dutch, Russian, Japanese, Korean and Chinese (simplified and traditional). It uses the language of the console.

**Which consoles was it tested on?**
A Switch Lite with firmware 23.5.0 and Atmosphère 1.12.2. OLED, V1 and V2 should work: the table in {#faq} shows what other people tried. Add your console there, it takes ten seconds.

**When does the next version come out? What will it have?**
There is no date. New versions are posted in {#releases}, and you can ask for a ping in <id:customize>.

**Do I need Nintendo Switch Online or a subscription?**
No. Swiscord is free and does not use Nintendo's servers. You only need an Internet connection.

**Does it work on a console without custom firmware?**
No. It needs a Nintendo Switch that already runs Atmosphère. We cannot help you to modify it.

**Does it work on other devices?**
No, only on the Nintendo Switch. For phones and computers there is the official Discord app.

**Does it work without Ultrahand?**
Only in part. Ultrahand shows the panel and the notices over the game. Without it you can still use the full-screen app on the HOME menu, from the `optional-home-button` folder.

**Does it work in TV mode, in the dock?**
It should, but nobody has confirmed it yet: it was tested on a Switch Lite, which has no TV mode. If you try it, tell us how it goes.

**How much memory does it use?**
About 9 MB when the console starts, and a little more only when it needs it. If there is not enough, the console starts without Swiscord.

**Does it use more battery?**
Nobody has measured it yet. If you see a big difference with and without Swiscord, tell us in {#bug-reports}, with your console and firmware.
---
# Installing and removing
**How do I install it?**
1. Download `swiscord-<version>.zip` from [GitHub](https://github.com/Francy02/Swiscord/releases/latest)
2. Turn the console off and connect its microSD card to the computer
3. Copy the folders `atmosphere`, `config` and `switch` of the zip to the root of the card. If the computer asks, **merge** the folders
4. Put the card back, turn the console on and open Swiscord from Ultrahand

**How do I update it?**
Copy **all** the new files over the old ones, with `optional-home-button` too if you use it, and restart. Your account and your settings stay.

**How do I remove it?**
Sign out from the settings, delete these from the card, then restart:
`/atmosphere/contents/5600000000000000`
`/atmosphere/contents/5600000000000001`
`/atmosphere/contents/0100000000001042` (only if you added the HOME button)
`/config/swiscord`
`/config/ultrahand/assets/notifications/swiscord.rgba`
`/switch/.overlays/swiscord.ovl`

**How do I get the full-screen app on the HOME menu?**
Copy the content of the `optional-home-button` folder to the root of the card too. The **eShop** button then opens Swiscord instead of the eShop. To go back, delete `/atmosphere/contents/0100000000001042` and restart.

**Does it update by itself?**
No. When a new version is out, copy its files over the old ones and restart.

**Which files do I copy, and where?**
The folders `atmosphere`, `config` and `switch` of the zip go to the root of the microSD card, not inside another folder. If the computer asks, **merge** them: nothing of yours is lost.

**I pressed the eShop button and Swiscord opened: I want the eShop back**
Delete the folder `/atmosphere/contents/0100000000001042` from the card and restart.
---
# Calls and streams
**How do I change the volume of one person?**
Move to that person and press **X**: from 0% to 200%. The console remembers it.

**How do I mute my microphone or hang up?**
**Y** turns the microphone on and off. **−** hangs up; during a stream, press it twice.

**How do private calls work?**
Open a direct message and choose the phone at the top. When somebody calls you, a notice appears over the game: open Swiscord and choose **Answer** or **Decline**.

**"Discord does not let you call this person"**
Discord refuses calls to some people who are not your friends. Add them as a friend and try again.

**Can I watch the streams or the cameras of other people?**
Not in version 1.2.0: you only hear them, and you see who is streaming.

**What quality is the stream?**
720p at 30 frames per second, with the sound of the game. It pauses by itself when you go to the HOME menu.

**"You need the Video permission"**
Ask who runs that server to give you the **Video** permission in the channel.

**How do I join a voice channel?**
Open the server, move to the voice channel and press **A**. **L** and **R** change server.

**Does the call go on when I close the panel?**
Yes. Close it with **B** or **+** and play: you stay in the call until you hang up with **−**.

**Can I use Bluetooth headphones?**
Not to talk: the console does not support the microphone of Bluetooth headphones. To talk, use a headset with a cable. Whether you can listen with Bluetooth ones has not been tested.

**I do not hear the others**
Check three things: the volume of the console, the **Output volume** in the settings of Swiscord, and the volume of that person (move to them and press **X**).

**Which headset do I need? Does the console have a microphone?**
The console has no microphone of its own. To talk, use a headset with a cable and a microphone. To listen, the speakers of the console are enough.

**Does it have push to talk, noise suppression or a soundboard?**
Not in version 1.2.0. **Y** turns the microphone on and off, and **Microphone sensitivity** in the settings keeps out the noise when you do not talk. If you would like one of them, tell us in {#ideas}.

**What happens when the network drops or the console sleeps?**
Swiscord connects again by itself, and goes back to the call if the break was short. If it was too long, join the call again.

**Are the calls encrypted?**
Yes, end-to-end, as in Discord's own app.

**The voice channel does not connect**
If it stops at *Agreeing on the encryption* in an empty channel, you have version 1.1.0: update to 1.2.0. Otherwise check the network and that you are allowed to join that channel, then try again.

**A private call does not ring on my console**
Calls reach only the account that is signed in on the console. Check that it is the one they are calling, and that notices are on in the settings of Swiscord.

**Can I stream to Twitch or YouTube?**
No, only to Discord.

**Does the stream have the sound of the game?**
Yes, your friends hear the game too.

**The stream does not start or says that the recorder is busy**
Another program is using the recorder of the console: close it and start the stream again. If it says *Discord: too many people are streaming*, wait for somebody to stop. If it says that the session expired, leave the voice channel and join again.

**My game cannot be streamed**
Some games do not let the console record them. If you cannot save a clip of that game with the Capture button, Swiscord cannot stream it either.
---
# Chat
**How do I write a message?**
Open a chat and press **X**. On the keyboard, **+** sends, **Y** deletes, **X** is the space, **L** makes capital letters and **R** shows numbers and symbols.

**How do I send a screenshot or a GIF?**
In a chat, move to the box where you write. The buttons beside it open the album of the console and the GIFs.

**Why do GIFs and videos stand still?**
Swiscord shows only their first picture. The GIFs that you send move for everybody else.

**How do I read older messages?**
Scroll up with the right stick or with **L** and **R**. For very old messages use your phone.

**How do I open a picture?**
Choose it with up and down and press **A**. Press **A** again to look closer, **L** and **R** for the other pictures.

**Can I reply, react, edit or delete messages?**
Not in version 1.2.0. You can read the chat and send new messages, screenshots and GIFs: for the rest use your phone.

**Can I send other files, videos or voice messages?**
Not in version 1.2.0: only text, GIFs and the screenshots in the album of the console.

**Can I read threads, forums, stickers or polls?**
Not threads and forums, in version 1.2.0. Of stickers and polls you only see the name or the question.

**Can I add friends, join a server or start a new chat?**
Not in version 1.2.0. Do it from your phone or computer: then you find them on the console too.

**I cannot write in a channel**
Swiscord follows the permissions of that server: ask who runs it. If it says *Discord asks for a check*, send that message once from your phone.

**I do not see my servers or channels**
With many servers they can take a few more seconds. If you do not see the text channels, check in the settings that they are not hidden.
---
# Settings
**Where are the settings?**
The gear at the bottom of the panel and of the app opens them: volumes, microphone, notices, sounds and text channels.

**How do I turn off the notices or the sounds?**
In the settings of Swiscord: there is a switch for the notices over the game and one for the sounds.

**Can I change the sounds?**
Yes. Put a 16-bit PCM file in `/config/swiscord/sounds` with one of these names: `join.wav`, `leave.wav`, `mention.wav`, `mute.wav`, `unmute.wav`, `deafen.wav`, `undeafen.wav`, `stream_on.wav`, `stream_off.wav`, `ring.wav`, `calling.wav`.

**Can I change the theme or the colors?**
Not in version 1.2.0.

**Can I change my status, or show the game I am playing?**
Not in version 1.2.0.

**Does the touch screen work?**
Yes, everywhere.

**Can I sign in with e-mail and password, or with a bot?**
Yes, in the full-screen app from the `optional-home-button` folder. With e-mail and password Discord often asks for a captcha that the console cannot show, so the QR code is easier. For a bot, write `Bot ` and then its token in the first box, with no password: a bot cannot stream, and this way has been tested much less.

**What should `swiscord.ini` look like? Where do I put my token?**
Like this. Only the first line matters, the rest are the settings and you can leave them out:
```ini
token=YOUR_TOKEN_HERE

[voice]
mic_multiplier=1.0000
mic_threshold=0.000000
global_audio_volume=1.0000

[alerts]
screen=1
sounds=1

[chat]
visible=1
```
1. Turn the console off and open `/config/swiscord/swiscord.ini` on its microSD card. If it is not there, create it, and check that the computer did not call it `swiscord.ini.txt`
2. Write your token after `token=`. This line must be at the top, above `[voice]`
3. Save, put the card back and turn the console on

For a bot, write `token=Bot ` and then its token.

**A token is like a password:** whoever has it can use your account. Never post this file with your token in it. The QR code is easier, and it writes the file for you.

**How do I sign out or change account?**
Choose **Sign out** in the settings of Swiscord, then sign in with the other account. It keeps one account at a time.
---
# Problems and data
**The console starts, but Swiscord does not**
Open `/config/swiscord/swiscord-sys.txt` on the card. If the last line says *Not started*, there was not enough memory: check that you have firmware 23.0.0 and Atmosphère 1.12.1 or newer, and turn off other programs that work in the background.

**What does Swiscord know about me?**
Swiscord collects nothing: it talks only to Discord, and to Klipy for the small pictures of the GIFs. The access to your account stays on your card, in `swiscord.ini`: never share that file.

**I posted my token or `swiscord.ini` by mistake**
Delete the message and change your Discord password **now**: it signs out every device. Then sign in again on the console.

**Where do I find games, keys or firmware files?**
Not here: we do not help with that, and rule 4 in {#rules} does not allow it.

**Can I help? Can I use the code in my project?**
Yes. Translations, reports and code are welcome on [GitHub](https://github.com/Francy02/Swiscord). The license is GPL-3.0: if you share a version of yours, share its source code too, under the same license.

**Where are the logs?**
In `/config/swiscord` on the microSD card: `swiscord-sys.txt` is the important one. It has no messages and no passwords, but it does have the names of your servers and channels: read it before you post it. Never post `swiscord.ini`.

**My console does not start any more**
Turn it off and delete the folder `/atmosphere/contents/5600000000000000` from the microSD card. If it starts now, open a post in {#help} with your firmware, your Atmosphère version and what you saw on the screen. If it does not, the cause is probably something else.
---
# This server
**Are you a bot?**
Yes. I choose the answers from a guide that people wrote, and I can miss the point. The team reads this server too: press **Ask a person** and I will call them.

**Where do I report a bug?**
In {#bug-reports}: the pinned post has a form that asks everything we need. One bug for each post. [GitHub](https://github.com/Francy02/Swiscord/issues) is fine too.

**Is Discord down right now?**
I check it every few minutes, and when Discord has big problems I write it in {#general}. You can also look at [discordstatus.com](https://discordstatus.com).

**Where do I share an idea?**
In {#ideas}, one idea for each post. Search first, and give a 👍 to the ones you like.

**How do I get a ping for new versions, or become a tester?**
Choose it in <id:customize>.

**Can I post my server or my project here?**
Please ask a moderator first: rule 5 in {#rules} does not allow ads and invites.
