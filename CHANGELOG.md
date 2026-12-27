# What is new

**English** · [Italiano](CHANGELOG.it.md)

## 1.2.0

### New

- **Private calls.** Call a friend or a group from the console, and answer when they
  call you. It keeps ringing over the game, with the name and the picture of who is
  calling. You can stream the game in these calls too.
- **Pictures in the chat.** You see what people send, and **A** makes a picture as large
  as the screen. Press it again to look closer, **L / R** for the other pictures.
- **Send your screenshots.** Choose one from the album of the console, check it and send
  it, with a message if you want.
- **Send a GIF.** The popular ones, or those you search for. On the console they stand
  still: everybody else sees them move.
- **The right stick scrolls** the lists and the chat.
- **The − button** answers, hangs up and calls. During a stream it asks twice, so nobody
  closes a call by mistake.

### Better

- **Less memory.** The part in the background takes about 9 MB when the console starts,
  instead of 17. It asks for more only when it needs it.
- **It looks at the memory first.** If there is not enough, the console starts without
  Swiscord, instead of stopping with an error on `0100000000000008`. That happened on
  firmware 20, 21 and 22, where nobody has tried this version yet.
- **No notices while you look at Swiscord.** When the panel or the app is open you only
  hear the sound.
- **The buttons always go back to the game.** Also when the panel stops because of an
  error: then Ultrahand starts again by itself.

### Fixed

- Entering an **empty voice channel** ended with an error after 30 seconds. Now you are in,
  and the voice starts when somebody else comes
  ([issue 1](https://github.com/Francy02/Swiscord/issues/1)).
- A message that could not be sent after you had closed its chat was lost in silence. Now a
  notice tells you.

### If you have 1.1.0

Copy **all** the new files over the old ones, `optional-home-button` too if you use it, and
restart. The part in the background now has two folders instead of one, and all the parts
must have the same version. Your account and your settings stay.

## 1.1.0

First public version: voice channels with end-to-end encryption, Go Live, chat, notices and
a panel over the game, sign-in with a QR code, a full-screen app behind the eShop button, 12
languages.
