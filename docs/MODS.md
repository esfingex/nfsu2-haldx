# Mods y herramientas locales

Los mods son **locales y opcionales**: se colocan en `mods/` (ignorado por
git) y el cartucho los descubre al arrancar. La consola `haldx` solo presta las
costuras genéricas de D3D9 (reemplazo de texturas y post-procesado); el
catálogo, el formato, los presets y las políticas viven en `nfsu2-haldx`.

Sin mods activos el juego usa sus reglas originales. Ningún mod modifica los
archivos del juego ni los guardados: los reemplazos se resuelven en memoria y
los assets de los mods (texturas, overlays, LUT, música) nunca se commitean ni
se incluyen en el tarball de release.

## Descubrimiento y manifiesto

El directorio de mods se busca en este orden:

1. `NFSU2_MODS_DIR` (variable de entorno).
2. `mods_dir` en `nfsu2-player.conf`.
3. `./mods` si existe.
4. `<game_root>/mods` si existe.

Cada mod es una carpeta con un manifiesto `mod.ini` (o `mod.conf`):

```text
mods/
  redux-hd/
    mod.ini
    NFSU2Redux.tpf
```

Ejemplo de `mod.ini`:

```ini
id = redux-hd
type = texture-tpf
file = NFSU2Redux.tpf
enabled = 1
priority = 10
```

Claves comunes:

- `id` (opcional): identificador del mod; si falta usa el nombre de la carpeta.
- `enabled`: activado por defecto (`1`). `enabled = 0` o `false` lo desactiva
  sin borrar archivos.
- `priority`: los mods se ordenan de menor a mayor prioridad (empate por `id`);
  el mayor pisa al menor cuando coinciden texturas, overlays o post-procesado.
- `type`: `texture-tpf`, `postfx`, `music`, `native`, `overlay`/`file-overlay`; si se
  omite y hay `overlay`, funciona como overlay.
- `overlay` (opcional, por defecto `files`): carpeta del mod con archivos
  sueltos que siguen la estructura del juego (por ejemplo
  `files/TRACKS/LOC4DYNTEX.BIN`). Si un archivo existe en el overlay, el
  cartucho usa el del mod en vez del archivo original. La búsqueda del host no
  distingue mayúsculas/minúsculas y el path debe ser relativo y seguro.
- `exclude_texture` (opcional): hashes TexMod de texturas que ese mod no debe
  reemplazar, separados por comas o espacios (por ejemplo
  `exclude_texture = 0x1234ABCD, 0x5678EF01`). La clave se puede repetir. Para
  esas texturas se conserva la textura original del juego (o la del mod de
  menor prioridad si existe); el resto del paquete sigue activo.
- `hide_texture` (opcional): hashes TexMod de texturas que se deben ocultar por
  completo; el runtime entrega un píxel transparente en lugar de la textura
  original o de la del mod. Admite la misma lista que `exclude_texture` y tiene
  prioridad sobre el reemplazo del paquete. Sirve para quitar un logo o una
  textura puntual sin modificar los archivos del juego ni apagar el mod.

Un mod sin archivos activos (ni texturas, ni overlay, ni postfx, ni música, ni
feature nativo, ni texturas ocultas) se descarta con un aviso en el log.

Para revisar los manifiestos sin lanzar el juego:

```bash
./scripts/doctor.sh
# o tras instalar:
~/.local/share/nfsu2-haldx/bin/nfsu2-doctor --strict
```

`doctor` valida `mod.ini`/`mod.conf`, avisa de TPFs, LUT o carpetas de música
faltantes, líneas inválidas, ids duplicados y conflictos (varios PostFX o mods
de música activos, o dos mods nativos con el mismo `feature`). Es de solo
lectura y no modifica manifiestos ni assets.

## Texturas (TexMod `.tpf`)

`type = texture-tpf` con `file = ruta.tpf` (relativa a la carpeta del mod).

El runtime lee el `.tpf` local, descifra sus entradas y reemplaza la textura
cuando coincide el hash de la superficie D3D9. Los DDS comprimidos DXT1/3/5 se
suben con su cadena de mipmaps original; los BMP se expanden a BGRA8 con
mipmaps generados. No hace falta TexMod, ReShade ni DLLs ASI de Windows; el
juego original y sus archivos no se modifican.

Las texturas decodificadas se guardan en una caché LRU por memoria. El
presupuesto se calcula automáticamente al arrancar a partir de la **memoria
disponible** del sistema (`MemAvailable` en Linux: un cuarto, acotado a
256 MiB–8 GiB), o se fija con `NFSU2_TEXTURE_CACHE_MB` / `texture_cache_mb`
(hasta 16 GiB). Un prefetch asíncrono en segundo plano decodifica los TPF al
iniciar, con workers según CPUs (`NFSU2_TPF_PREFETCH=0`/`tpf_prefetch=0` lo
desactiva y `NFSU2_TPF_PREFETCH_THREADS=N`/`tpf_prefetch_threads=N` fija los
hilos) para mantener las texturas en memoria y no volver a descifrar e inflar
el TPF en cada cambio de pantalla.
Si una carga tarda, la telemetría emite una línea `spike max_ms=... hash_ms=...
tpf_ms=... cb_ms=... dec=... hit=... ev=... cache_mb=... file_kb=...
read_ms=... open_ms=... reads=... opens=...` que separa hash/callback TPF,
decodificación y tiempo/bytes de archivos HLE del juego.

`exclude_texture` y `hide_texture` permiten afinar un paquete sin editarlo.
Por ejemplo, para usar Redux HD pero conservar una textura puntual del juego:

```ini
id = redux-hd
type = texture-tpf
file = NFSU2Redux.tpf
enabled = 1
priority = 10
exclude_texture = 0x1234ABCD
hide_texture = 0x5678EF01
```

Para **Redux HD Textures**:

1. Descargá el paquete desde tu cuenta de Nexus.
2. Extraé `NFSU2Redux.tpf` en `mods/redux-hd/`.
3. Creá `mods/redux-hd/mod.ini` como el ejemplo anterior.
4. Lanzá con `scripts/play.sh`.

Los assets del mod nunca se commitean ni se incluyen en el tarball de release.

Agradecimiento especial a **Awesome Mods** (`epicawesomemods`) por
**Need for Speed Underground 2 Redux HD Textures** («ReduxHD»), publicado en
<https://www.nexusmods.com/needforspeedunderground2/mods/13>. El paquete no se
redistribuye aquí: cada usuario lo descarga desde su página original y respeta
sus condiciones.

## Overlays de archivos

`type = overlay` (o `file-overlay`) reemplaza archivos completos del juego por
otros colocados en la carpeta `overlay` del mod (por defecto `files/`):

```text
mods/mi-overlay/
  mod.ini
  files/
    TRACKS/LOC4DYNTEX.BIN
```

```ini
id = mi-overlay
type = overlay
overlay = files
enabled = 1
priority = 20
```

Los archivos se resuelven por ruta relativa normalizada (sin distinguir
mayúsculas/minúsculas) mediante el hook `resolve_host_path` de `GameProfile`;
el resto del árbol del juego sigue saliendo de `game_root`.

## PostFX y LUT de color

`type = postfx` activa el pase nativo de post-procesado de `haldx::d3d9`
(contraste, saturación, nitidez y brillo, opcionalmente con una LUT de color).
Solo se aplica el mod `postfx` de mayor prioridad.

Presets disponibles (valores base; las claves individuales los sobrescriben):

| `preset` | `contrast` | `saturation` | `sharpen` | `brightness` |
|---|---:|---:|---:|---:|
| `default` (u omitido) | 1.05 | 1.08 | 0.30 | 0.00 |
| `subtle` | 1.03 | 1.04 | 0.15 | 0.00 |
| `vivid` | 1.08 | 1.18 | 0.35 | 0.00 |
| `cinematic` | 1.06 | 1.06 | 0.25 | 0.03 |
| `sharp` | 1.03 | 1.05 | 0.55 | 0.00 |
| `none` / `neutral` | 1.00 | 1.00 | 0.00 | 0.00 |

Claves:

- `preset`: uno de los presets de la tabla; un preset desconocido avisa y usa
  los valores por defecto.
- `contrast`, `saturation`, `sharpen`, `brightness`: valores escalares
  opcionales que sobrescriben al preset.
- `lut = ruta.png`: LUT de color opcional, relativa a la carpeta del mod.
  Debe ser un PNG de 8 bits RGB/RGBA sin entrelazado, de `N*N` píxeles de ancho
  por `N` de alto (`2 <= N <= 64`), con las slices de azul a lo largo de U,
  rojo dentro de cada slice y verde en V. El archivo LUT es un asset local del
  mod.
- `lut_strength = 0..1`: mezcla de la LUT (por defecto 1). `0` desactiva la
  LUT. Si el PNG falta, es inválido o tiene dimensiones incorrectas, el mod
  avisa y se usa solo el PostFX escalar.

Ejemplo con preset y LUT locales:

```ini
id = postfx-lut
type = postfx
preset = cinematic
lut = luts/warm.png
lut_strength = 0.65
brightness = 0.035
enabled = 1
priority = 21
```

Los rangos efectivos los acota `haldx::d3d9`: contraste `0.25..2.5`,
saturación `0..2.5`, nitidez `0..2.5`, brillo `-0.5..0.5` y
`lut_strength` `0..1`.

## Música propia en FLAC

`type = music` toma una carpeta local de archivos `.flac` y los integra con la
música del juego. Por defecto (`native = 1`, `map = 1`, `random = 0`) los temas
reconocidos se inyectan en el propio stream de música de **EA Trax**, así que
el juego sigue controlando el orden, las playlists FE/IG, los sliders **Menu
Music Volume** y **Game Music Volume**, la pausa, el cambio de tema y el cartel
del tema. **No hace falta bajar Music Volume a 0** ni tocar archivos del juego.

```text
mods/custom-music/
  mod.ini
  music/
    tema1.flac
    tema2.flac
```

```ini
id = custom-music
type = music
dir = music          # carpeta con .flac, relativa al mod (default: music)
native = 1           # inyectar en el stream EA Trax del juego (default: 1)
volume = 0.8         # 0..1 (solo reproductor independiente; default: 0.8)
loop = 1             # repetir la lista al terminar (independiente; default: 1)
shuffle = 0          # orden aleatorio (independiente; default: 0)
map = 1              # mapear por tags/nombre al catálogo EA Trax (default: 1)
fallback_original = 1 # usar el tema original si falta un FLAC del catálogo (default: 1)
random = 0           # elegir cualquier tema disponible al azar (default: 0)
enabled = 1
priority = 30
```

Detalles:

- Se buscan archivos `.flac` (sin distinguir mayúsculas/minúsculas) de forma
  recursiva dentro de `dir` y se ordenan por ruta. Solo se usa el mod `music`
  de mayor prioridad.
- Con `map = 1` (por defecto), los FLAC se asocian al catálogo real de 27
  pistas de EA Trax usando las etiquetas `TITLE`/`ARTIST`/`ALBUM` y el nombre
  del archivo. Ver el catálogo completo y ejemplos de nombres en
  [`SOUNDTRACK.md`](SOUNDTRACK.md). Con `map = 0` se usa la carpeta completa
  como una única lista, sin catálogo.
- **Modo nativo (`native = 1`, `map = 1`, `random = 0`, valor por defecto):**
  el runtime engancha el arranque de canción del juego (`0x004580E0`) y el
  lector del stream de música (`0x0072D18D`). Cuando el juego inicia un tema del
  catálogo, el lector entrega PCM del FLAC mapeado en lugar del audio original,
  pero mantiene el reloj y el fin de stream del lector original del juego. Así
  EA Trax conserva sus playlists FE/IG, volumen de menú/juego, pausa y paso al
  siguiente tema. Si el FLAC falta, está corrupto o no se puede decodificar:
  - con `fallback_original = 1` (default) se deja intacta la salida del lector
    original, así que el juego reproduce su propio tema EALayer3 original
    (desde `SDATA/sdat.viv` de la copia legal del usuario; en este camino no
    interviene `libmpg123`);
  - con `fallback_original = 0` ese tema queda en silencio.
  El fin de cada canción lo marca el stream original del juego: si el FLAC es
  más corto queda silencio hasta el fin del tema original, y si es más largo se
  corta en el fin del tema original. La decodificación del FLAC empieza al
  iniciar la canción en segundo plano; puede haber un silencio muy breve hasta
  que está lista. Si no hay ningún FLAC reconocido del catálogo, el mod vuelve
  automáticamente al reproductor independiente.
- **Reproductor independiente (`native = 0`, `map = 0` o `random = 1`):**
  reproduce una playlist propia por el mezclador PCM del mod (salida estéreo
  float a 48 kHz con resampling) con `volume`, `loop` y `shuffle`. En este modo
  el runtime silencia automáticamente el stream de música del juego (solo la
  música; los SFX no se tocan), por lo que tampoco hace falta poner Music
  Volume en 0. El volumen lo controla la clave `volume` del mod y la pausa /
  cambio de pista los controla la playlist del mod, no EA Trax.
- Con `map = 1` y `native = 0`, el reproductor independiente ordena los FLAC
  reconocidos según el índice del catálogo y los separa en playlists **FE**
  (menús/frontend, flujo 3) e **IG** (carreras/gameplay, flujo 6), cambiando
  según el flujo del juego; los archivos no reconocidos se agregan como extras
  al final de ambas listas.
- Con `fallback_original = 1` en modo independiente, si falta el FLAC de alguno
  de los 27 temas, el mod decodifica el tema original desde
  `SDATA/sdat.viv` (BIG4 + EALayer3 v1a con `libmpg123`) y lo reproduce como
  cualquier pista. Si `libmpg123` no estaba al compilar o falta `sdat.viv`,
  esos temas se omiten con un aviso. Con `fallback_original = 0` solo se
  reproducen los FLAC presentes.
- Con `random = 1`, se ignora la separación FE/IG y se elige un tema al azar
  del conjunto completo disponible (FLAC + fallback original, o todos los FLAC
  si `map = 0`), sin repetir ninguno hasta recorrer todos; al terminar el ciclo
  se vuelve a mezclar. `loop = 1` repite el ciclo; `loop = 0` lo termina. El
  modo aleatorio usa el reproductor independiente y silencia el stream de
  música del juego, porque el orden de EA Trax pertenece al juego.
- La decodificación es con `libFLAC` (sin pérdida) y se convierte a PCM estéreo
  de 16 bits; se aceptan FLAC mono o estéreo de 8 a 32 bits y 8–192 kHz (los
  de más de 16 bits se reducen a 16 bits). En el modo nativo el remuestreo al
  rate del mezclador del juego (`0x8b44c6`, normalmente 44100 Hz) es lineal por
  canal; en el independiente el mezclador del runtime remuestrea a 48 kHz.
- Archivos corruptos o con más de 2 canales se omiten con un aviso en el log;
  si no hay pistas válidas el mod queda inactivo. Los assets `.flac` son
  locales y nunca se versionan; el audio original se lee de la copia del
  usuario en tiempo de ejecución y tampoco se distribuye.

## Mods nativos

`type = native` activa una feature compilada en el cartucho (`feature = ...`).
Los hooks trabajan sobre la memoria del invitado y el runtime en cada frame;
no reescriben assets ni guardados. Si hay varias entradas de una feature con
parámetro, gana la de mayor prioridad; las booleanas quedan activas si
cualquiera lo está.

- `feature = no2_regen`: recarga gradual de nitro durante la carrera. `rate`
  es el porcentaje de nitro recuperado por segundo (por defecto `2.5`).

  ```ini
  id = no2-regen
  type = native
  feature = no2_regen
  rate = 2.5
  enabled = 1
  ```

- `feature = rubberband`: controla el rubber-banding de la IA en carreras de
  circuito. `mode = off` (valor por defecto si se omite) quita el catch-up por
  completo: la IA no frena cuando va adelante ni recibe impulso cuando va
  detrás; `mode = noboost` solo quita el impulso cuando la IA va detrás;
  `mode = original` (también `on` o `default`) deja el comportamiento original
  del juego. Es opcional y se recomienda dejarlo desactivado para conservar el
  balance original de la IA.

  ```ini
  id = no-rubberband
  type = native
  feature = rubberband
  mode = off
  enabled = 0
  ```

- `feature = unique_visuals`: tras vencer a Caleb, habilita todas las piezas
  visuales únicas (nivel 4) en las tiendas de cualquier auto de carrera, como
  ya hacía el modo Customize del juego.

  ```ini
  id = unique-visuals
  type = native
  feature = unique_visuals
  enabled = 1
  ```

- `feature = fe_lights`: mantiene encendidas las luces de los autos en los
  menús/turntables del frontend (menú principal, garaje y tiendas), sin
  cambiar el comportamiento de luces en el mundo. Se aplica mientras el flujo
  del juego está en el frontend y se restaura al salir o desactivar el mod.

  ```ini
  id = keep-lights
  type = native
  feature = fe_lights
  enabled = 1
  ```

- `feature = drag_steering`: en carreras de drag mantiene el controlador de
  conducción normal (dirección libre) en vez del controlador de carriles del
  juego. Es opcional y viene desactivado en la configuración local recomendada
  para conservar la mecánica original del drag.

  ```ini
  id = drag-steering
  type = native
  feature = drag_steering
  enabled = 0
  ```

## Preservar el juego original por defecto

- Todos los extras son mods locales opt-in; si `mods/` está vacío el cartucho
  no cambia la jugabilidad.
- `no-rubberband` y `drag-steering` quedan desactivados (`enabled = 0`) en la
  configuración local recomendada: activarlos cambia la IA o la conducción de
  drag respecto del juego original.
- `unique-visuals`, `keep-lights` y `no2-regen` son mejoras de comodidad
  opcionales.
- ReduxHD, los overlays, los presets PostFX y las LUT son visuales opcionales;
  sus assets se descargan/generan localmente y no se versionan.

## Editor gráfico de guardado

```bash
cd /ruta/a/nfsu2-haldx
./scripts/save-editor.sh
```

Abre una ventana con el perfil detectado automáticamente (o podés elegir
archivo/carpeta). Solo muestra autos **propios y desbloqueados**, con una
pestaña por auto; los presets, slots vacíos y autos bloqueados no aparecen.

En cada pestaña de auto:

- Las diez categorías de rendimiento se muestran con su nivel real guardado.
- Solo las categorías que el auto **ya posee** se pueden editar. Las categorías
  faltantes quedan bloqueadas y no se pueden agregar desde el editor; hay que
  desbloquearlas en el juego.
- Los niveles de las categorías ya compradas se pueden ajustar manualmente;
  las categorías faltantes siguen bloqueadas. El editor **no sube** piezas
  automáticamente (unas piezas de nivel 1 siguen siendo nivel 1).
- El botón **Optimizar ajuste fino (mantener piezas actuales)** calcula
  automáticamente los cinco reglajes de dyno del auto (URL, Calle X, Derrape,
  Aceleración y Circuito) usando únicamente las piezas y niveles que el auto
  ya tiene. Ajusta muelles, amortiguadores, barras estabilizadoras, altura,
  inclinación, agarre, frenos, carga aerodinámica, N2O, relación final/marchas
  y las curvas de par de ECU/turbo según el modo de conducción. No cambia
  niveles, paquetes de rendimiento, partes visuales, flags de piezas únicas ni
  otros datos del auto.
- Se muestra una vista previa de las métricas de física del juego para el auto
  actual y para los cambios sin aplicar: potencia (hp/kW), par (Nm), masa (kg),
  velocidad máxima (km/h), rating y clase. Se calculan con las tablas reales de
  `GLOBAL/GLOBALB.BUN` (CarTypeInfo + tabla de paquetes de rendimiento), los
  paquetes instalados del auto y la curva guardada del modo elegido.
- El selector de modo (URL, Calle X, Derrape, Aceleración, Circuito) permite
  ver las métricas de cada uno de los cinco setups guardados y del ajuste
  optimizado antes de aplicar.

La pestaña **Perfil** mantiene el banco, el modo de guardado y las opciones de
limpieza de mods. Al abrir el editor (y al pulsar **Refrescar** si el juego
guardó datos nuevos) se crea automáticamente un backup del perfil activo y de
`GARAGE.DAT` si cambió respecto al último backup. El botón **Crear backup
ahora** fuerza una copia manual en cualquier momento.

**Aplicar cambios** crea un backup con fecha/hora antes de escribir y actualiza
los checksums; si existe `GARAGE.DAT`, actualiza su huella del perfil.
**Restaurar backup anterior** recupera la copia más reciente del perfil (y su
`GARAGE.DAT` emparejado si existe) y guarda antes una copia del estado actual;
la fecha/hora del archivo activo se muestra en **Archivo modificado**.

## Save y limpieza al quitar mods

`tools/save_tool.py` trabaja sobre una copia del perfil y hace backup antes de
escribir:

```bash
# Ver estado del perfil, banco, checksums, autos propios y métricas
tools/save_tool.py inspect "/ruta/NFS Underground 2/sfx/sfx"

# Resellar checksums y quitar autos de tipos que no existen en el juego base
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --strip-mod-cars

# Editar banco y modo de guardado
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --set-bank 500000 --set-save-mode prompt

# Editar una categoría ya comprada (auto/índice/categoría=nivel)
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --set-level career:1:3=2

# Optimizar automáticamente el ajuste fino de todos los autos propios
# (mantiene los niveles de rendimiento actuales; no sube piezas)
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --optimize-tuning

# Optimizar el ajuste fino de un auto puntual (repetible)
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --optimize-tuning-car career:1

# Opcional heredado: subir a nivel 3 solo categorías ya presentes
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --improve-existing

# Probar sin escribir archivos
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --set-level career:1:3=2 --dry-run

# Crear un backup manual del perfil y GARAGE.DAT
tools/save_tool.py backup "/ruta/NFS Underground 2/sfx/sfx"

# Restaurar el último backup automático
tools/save_tool.py restore "/ruta/NFS Underground 2/sfx/sfx"

# Además borrar sidecars de mods (MODPARTS.DAT, MODPARTS.NEW, BF/)
tools/save_tool.py repair "/ruta/NFS Underground 2/sfx/sfx" --strip-mod-cars --clean-sidecars
```

El perfil debe ser el archivo `20CM` de 54,966 bytes (o la carpeta que lo
contiene). Si `GLOBAL/GLOBALB.BUN` no se detecta desde la ruta del perfil, se
puede indicar `--game-root "/ruta/Need for Speed Underground 2"` o exportar
`NFSU2_GAME_ROOT` para habilitar métricas, edición de categorías y ajuste fino
automático. Los autos de `GARAGE.DAT` se listan como `garage:N` y se editan con
las mismas reglas. El editor nunca modifica partes visuales ni otros bytes
ajenos a la categoría o al reglaje elegido; el ajuste fino solo cambia los
cinco bloques de reglaje del auto seleccionado y conserva sus niveles de
piezas actuales.
