# Before you install
**What do I need?**
A Switch that already runs Atmosphère, with **firmware 23.0.0 or newer** and **Atmosphère 1.12.1 or newer**, plus [Ultrahand](https://github.com/ppkantorski/Ultrahand-Overlay) for the panel over the game. To talk, a headset with a microphone.

**Does it work on older firmware?**
No. On 20, 21 and 22 there is not enough memory for programs like this one.

**Does it work on Switch 2?**
No.

**Can my Discord account be banned?**
Yes, it can happen. Discord does not allow unofficial clients on personal accounts, and there is no way to make it safe. **Use a second account**, not one you care about.

**Can my console be banned?**
Any custom firmware carries that risk, with or without Swiscord.

**Can you help me modify my console?**
Sorry, no. We only help with Swiscord itself.
---
# Signing in
**How do I sign in?**
The QR code. On your phone, open Discord with the account you want on the console, go to the settings, choose **Scan QR Code** and point at the console.

Only confirm a code that is on **your own** console. If somebody sends you one, they want your account.

**Discord keeps asking for a captcha**
The captcha comes from Discord, and the console cannot show it. Trying over and over usually makes it worse: wait a few hours, then try the QR code again.

**The QR code does not appear**
Check that the console is online, and that its date and time are right.

**How do I sign out if I no longer have the console?**
In Discord, on your phone or computer: settings, **Devices**, and sign that device out. Changing your password works too.
---
# Using it
**How do I open it?**
From Ultrahand. In its settings you can also choose a combination of buttons that opens Swiscord straight away in any game.

**Nobody hears me**
The console has no microphone: you need a headset with one. Then open the settings of Swiscord and look at **Microphone sensitivity** while you talk. If the bar does not turn green, move it to the left.

**How do I stream a game?**
Join a voice channel or a private call, choose **Stream the game**, close the panel and play. A few games do not let the console record them, so they cannot be streamed.

**Does it slow my games down?**
Voice and chat should not be felt. While you stream a very heavy game, your friends may see it stutter a little.

**Does it work with SysDVR?**
Yes. The console has only one recorder, so Swiscord stops SysDVR while you stream and starts it again afterwards.
---
# If something goes wrong
**The console stops at startup with an error on `0100000000000008`**
That is version 1.1.0 without enough memory. Turn the console off, delete the folder `/atmosphere/contents/5600000000000000` from the microSD card and turn it on again. Then check your firmware and Atmosphère versions.

**"The background service does not answer"**
Restart the console. If it stays, copy **all** the files of the zip again: every part must have the same version.

**Swiscord is not in Ultrahand**
Check that `/switch/.overlays/swiscord.ovl` is on the card.

**No notices over the game**
They must be on both in the settings of Swiscord and in those of Ultrahand.

**Still stuck?**
Open a post in {#help} and we will have a look.
