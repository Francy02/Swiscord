# Novità

[English](CHANGELOG.md) · **Italiano**

## 1.2.0

### Nuovo

- **Chiamate private.** Chiami un amico o un gruppo dalla console, e rispondi quando ti
  chiamano. Continua a squillare sopra il gioco, con il nome e la foto di chi chiama. Anche
  in queste chiamate puoi trasmettere il gioco.
- **Immagini nella chat.** Vedi quello che manda la gente, e **A** apre un'immagine a tutto
  schermo. Premilo ancora per guardarla da vicino, **L / R** per le altre immagini.
- **Invia i tuoi screenshot.** Ne scegli uno dall'album della console, lo controlli e lo
  invii, con un messaggio se vuoi.
- **Invia una GIF.** Quelle del momento, o quelle che cerchi. Sulla console restano ferme:
  tutti gli altri le vedono muoversi.
- **La levetta destra scorre** gli elenchi e la chat.
- **Il tasto −** risponde, riattacca e chiama. Durante una diretta chiede due volte, così
  nessuno chiude una chiamata per sbaglio.

### Migliorato

- **Meno memoria.** La parte in background occupa circa 9 MB quando la console si avvia,
  invece di 17. Ne chiede altra solo quando le serve.
- **Prima guarda la memoria.** Se non basta, la console si avvia senza Swiscord, invece di
  fermarsi con un errore su `0100000000000008`. Succedeva sui firmware 20, 21 e 22, dove
  questa versione non è ancora stata provata da nessuno.
- **Nessun avviso mentre guardi Swiscord.** Con il pannello o l'app aperti senti solo il
  suono.
- **I tasti tornano sempre al gioco.** Anche quando il pannello si ferma per un errore: in
  quel caso Ultrahand riparte da solo.

### Corretto

- Entrare in un **canale vocale vuoto** finiva con un errore dopo 30 secondi. Ora sei dentro,
  e la voce parte quando arriva qualcun altro
  ([segnalazione 1](https://github.com/Francy02/Swiscord/issues/1)).
- Un messaggio che non riusciva a partire dopo che avevi chiuso la sua chat si perdeva in
  silenzio. Ora te lo dice un avviso.

### Se hai la 1.1.0

Copia **tutti** i file nuovi sopra quelli vecchi, anche `optional-home-button` se lo usi, e
riavvia. La parte in background ora ha due cartelle invece di una, e tutte le parti devono
avere la stessa versione. Il tuo account e le impostazioni restano.

## 1.1.0

Prima versione pubblica: canali vocali con cifratura end-to-end, Go Live, chat, avvisi e un
pannello sopra il gioco, accesso con codice QR, app a schermo intero dietro il pulsante eShop,
12 lingue.
