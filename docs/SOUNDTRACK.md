# Listado real de música (EA Trax) y mapeo de FLAC

El catálogo que usa el mod `type = music` es el de la tabla real de EA Trax
del ejecutable `SPEED2.EXE` (27 entradas). El juego no trae los audios en
`mods/`; cada usuario aporta sus propios `.flac` y el mod los asocia al tema
correspondiente para respetar el orden y el contexto original. Con
`native = 1` (default), los FLAC reconocidos se inyectan en el stream de
música EA Trax del juego; con `native = 0` o `random = 1` se usa el
reproductor independiente del mod.

## Catálogo

`FE` = frontend/menús; `IG` = in-game/carreras.

| # | Título | Artista | Álbum | Uso |
|---:|---|---|---|---|
| 0 | Riders on the Storm (Fredwreck Remix) | Snoop Dogg feat. The Doors | Need for Speed Underground 2 Exclusive | FE |
| 1 | I Need Speed | Capone | Need for Speed Underground 2 Exclusive | FE |
| 2 | I Do | Chingy | PowerBallin' | FE |
| 3 | That'z My Name | Sly Boogy | Mistaken Identity | FE |
| 4 | LAX | Xzibit | Weapons of Mass Destruction | FE |
| 5 | Lean Back | Terror Squad | True Story | FE |
| 6 | Switch/Twitch | Fluke | Puppy | IG |
| 7 | Rush Hour | Christopher Lawrence | All or Nothing | IG |
| 8 | Rocket Ride (Soulwax Remix) | Felix Da Housecat | Devin Dazzle & the Neon Fever | IG |
| 9 | Hard EBM | Sin | Errare Digital EST | IG |
| 10 | Mind Killer (Jagz Kooner Remix) | FREELAND | Now & Them | IG |
| 11 | Nothing But You (Cirrus Remix) | Paul Van Dyk | Reflections | IG |
| 12 | E-Ville | Sonic Animation | Reality By Deception | IG |
| 13 | The Death & Resurrection Show | Killing Joke | Killing Joke | IG |
| 14 | Give It All | Rise Against | Siren Song of the Counter Culture | IG |
| 15 | Scavenger | Killradio | Raised on Whipped Cream | IG |
| 16 | Notice of Eviction | The Bronx | The Bronx | IG |
| 17 | No W | Ministry | Houses of the Molé | IG |
| 18 | In My Head | Queens of the Stone Age | Lullabies to Paralyze | IG |
| 19 | Determined | Mudvayne | *(sin álbum en la tabla)* | IG |
| 20 | I Am Weightless | Septembre | Rule 3: Conceal Your Intentions | IG |
| 21 | Crashing Foreign Cars | Helmet | Size Matters | IG |
| 22 | Back on a Mission | Cirrus | Back on a Mission | IG |
| 23 | Black Betty | SpiderBait | Tonight Alright | IG |
| 24 | Nobody | Skindred | Babylon | IG |
| 25 | Skeptic | Snapcase | Bright Flashes | IG |
| 26 | The Celebration Song | Unwritten Law | The Way | IG |

## Cómo mapea el mod

Con `map = 1` (valor por defecto del mod de música):

1. Lee las etiquetas Vorbis del FLAC (`TITLE`, `ARTIST`, `ALBUM`) y el nombre
   del archivo, normalizando mayúsculas, tildes, apóstrofos y signos.
2. Empareja cada archivo con el catálogo anterior. No importa si el archivo se
   llama `Chingy - I Do.flac`, `I Do.flac` o tiene tags `TITLE=I Do` /
   `ARTIST=Chingy`.
3. Cada tema reconocido ocupa su índice real de EA Trax (0..26). El modo
   nativo (`native = 1`, default) inyecta el FLAC cuando el juego inicia ese
   índice y deja que EA Trax decida el orden FE/IG, el volumen, la pausa y el
   paso al siguiente tema. El reproductor independiente (`native = 0`) arma
   playlists **FE** e **IG** ordenadas por ese índice y cambia según el flujo
   (`G_FLOW`): frontend (`3`) usa FE y gameplay (`6`) usa IG.
4. Los FLAC que no coinciden con el catálogo se agregan como extras al final
   de ambas playlists en el reproductor independiente; el modo nativo solo
   reemplaza temas del catálogo.
5. Si falta el FLAC de alguna de las 27 pistas y `fallback_original = 1`
   (default): tanto en modo nativo como independiente el mod decodifica ese
   tema en un hilo worker desde `SDATA/sdat.viv` (EALayer3 v1a con
   `libmpg123`) y lo inyecta en el stream; así el lector EALayer3 liftado del
   juego no consume CPU durante la reproducción. Si la decodificación host
   falla, el modo nativo deja pasar el audio original del stream como último
   recurso. La calidad es la del audio original del juego, aunque no se
   necesite ese archivo FLAC.
6. Con `random = 1`, se ignora la división FE/IG y se escoge un tema al azar
   del conjunto completo (FLAC + fallback original) en ciclos sin repetir,
   mezclando de nuevo al completar cada vuelta. Usa el reproductor
   independiente, que silencia automáticamente la música original del juego.

Con `map = 0` se desactiva el catálogo y se reproduce la carpeta completa como
una única lista ordenada (o aleatoria con `shuffle = 1` o `random = 1`), como
antes, en el reproductor independiente.

> Con el modo nativo por defecto ya **no** hace falta bajar **Music Volume** a
> 0: el audio del FLAC pasa por el mezclador de EA Trax del juego. En el
> reproductor independiente el runtime silencia solo el stream de música del
> juego; el volumen y el orden los controla el mod. Los archivos del juego no
> se modifican.
