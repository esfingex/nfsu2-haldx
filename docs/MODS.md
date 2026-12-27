# Mods

Los mods son locales: se colocan en `mods/` (ignorado por git) y el cartucho
los descubre al arrancar. La consola `haldx` solo presta las costuras genéricas
de D3D9; el catálogo, el formato y las políticas viven en `nfsu2-haldx`.

## Estructura

Cada mod es una carpeta dentro de `mods/` con un manifiesto `mod.ini`:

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

- `type = texture-tpf`: paquete de texturas TexMod (`.tpf`).
- `type = postfx`: pase nativo de post-procesado. Acepta `preset = subtle`,
  `vivid`, `cinematic`, `sharp` o `neutral`, que fija valores base de
  `contrast`, `saturation`, `sharpen` y `brightness` (por defecto 1.05, 1.08,
  0.30 y 0.0); las claves individuales sobrescriben al preset. También acepta
  `lut = ruta.png` y `lut_strength = 0..1` para aplicar una LUT de color
  opcional: PNG 8-bit RGB/RGBA no entrelazado de `N*N` por `N` píxeles (N
  entre 2 y 64), con las slices de azul a lo largo de U, rojo dentro de cada
  slice y verde en V. El archivo LUT es un asset local del mod.
- `type = native`: mod nativo compilado en el cartucho. Por ahora:
  - `feature = no2_regen`: recarga gradual de nitro; `rate` en porcentaje por
    segundo (por defecto 2.5).
  - `feature = rubberband`: controla el rubber-banding de la IA en carreras de
    carrera. `mode = off` quita el catch-up por completo (la IA no espera ni
    acelera según la distancia); `mode = noboost` solo quita el impulso cuando
    la IA va detrás; `mode = original` lo deja como el juego.
  - `feature = unique_visuals`: tras vencer a Caleb, habilita todas las piezas
    visuales únicas (nivel 4) en las tiendas de cualquier auto de carrera, como
    ya hacía el modo Customize del juego.
  - `feature = fe_lights`: mantiene encendidas las luces de los autos en los
    menús/turntables del frontend (menú principal, garaje y tiendas), sin
    cambiar el comportamiento de luces en el mundo.
  - `feature = drag_steering`: en carreras de drag mantiene el controlador de
    conducción normal (dirección libre) en vez del controlador de carriles del
    juego. Es opcional y viene desactivado localmente para conservar la
    mecánica original.
- `enabled = 0` lo desactiva sin borrar archivos.
- `priority`: si hay varios mods, el mayor pisa al menor cuando coinciden
  texturas u overlays.
- `overlay` (opcional, por defecto `files`): carpeta del mod con archivos
  sueltos que siguen la estructura del juego (por ejemplo
  `files/TRACKS/LOC4DYNTEX.BIN`). Si un archivo existe en el overlay, el
  cartucho usa el del mod en vez del archivo original.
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

También se puede configurar `mods_dir` en `nfsu2-player.conf` o
`NFSU2_MODS_DIR`. Si no se indica, se busca `./mods` y luego `<game_root>/mods`.

## Texturas (TexMod `.tpf`)

El runtime lee el `.tpf` local, descifra sus entradas y reemplaza la textura
cuando coincide el hash de la superficie D3D9. Los DDS comprimidos DXT1/3/5 se
suben con su cadena de mipmaps original; los BMP se expanden a BGRA8 con
mipmaps generados. No hace falta TexMod, ReShade ni DLLs ASI de Windows; el
juego original y sus archivos no se modifican.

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

## Editor gráfico de guardado

```bash
cd /home/esfingex/workspace/nfsu2-haldx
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
