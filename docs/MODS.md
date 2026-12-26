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
- `type = postfx`: pase nativo de post-procesado con `contrast`, `saturation`,
  `sharpen` y `brightness` (valores por defecto: 1.05, 1.08, 0.30, 0.0).
- `type = native`: mod nativo compilado en el cartucho. Por ahora:
  - `feature = no2_regen`: recarga gradual de nitro; `rate` en porcentaje por
    segundo (por defecto 2.5).
- `enabled = 0` lo desactiva sin borrar archivos.
- `priority`: si hay varios mods, el mayor pisa al menor cuando coinciden
  texturas u overlays.
- `overlay` (opcional, por defecto `files`): carpeta del mod con archivos
  sueltos que siguen la estructura del juego (por ejemplo
  `files/TRACKS/LOC4DYNTEX.BIN`). Si un archivo existe en el overlay, el
  cartucho usa el del mod en vez del archivo original.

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

## Editor gráfico de guardado

```bash
cd /home/esfingex/workspace/nfsu2-haldx
./scripts/save-editor.sh
```

Abre una ventana con el perfil detectado automáticamente (o podés elegir
archivo/carpeta), muestra nombre/checksums/autos de mods y permite cambiar
banco, modo de guardado, limpiar datos de mods y **maximizar prestaciones en
todos los autos propios**. Cada cambio hace backup.

El botón **Maximizar prestaciones (autos propios)** aplica el equivalente a
tener instaladas las piezas de rendimiento de nivel 3 en todas las categorías
(motor, turbo, ECU, transmisión, suspensión, neumáticos, frenos, peso, nitro y
partes especiales) en cada auto de carrera con `owned = 1` y desbloqueado. No
toca autos bloqueados, presets, partes visuales, tuning del dyno ni el resto
del perfil; los hashes de piezas se toman de la tabla real de `GLOBALB.BUN` y
se resella el checksum.

## Save y limpieza al quitar mods

`tools/save_tool.py` trabaja sobre una copia del perfil y hace backup antes de
escribir:

```bash
# Ver estado del perfil, banco, checksums y autos de mods
tools/save_tool.py inspect "/ruta/NFS Underground 2/MiPerfil"

# Resellar checksums y quitar autos de tipos que no existen en el juego base
tools/save_tool.py repair "/ruta/NFS Underground 2/MiPerfil" --strip-mod-cars

# Editar banco y modo de guardado
tools/save_tool.py repair "/ruta/NFS Underground 2/MiPerfil" --set-bank 500000 --set-save-mode prompt

# Maximizar prestaciones en todos los autos propios (owned=1, sin bloqueo)
tools/save_tool.py repair "/ruta/NFS Underground 2/MiPerfil" --max-performance

# Probar sin escribir archivos
tools/save_tool.py repair "/ruta/NFS Underground 2/MiPerfil" --max-performance --dry-run

# Además borrar sidecars de mods (MODPARTS.DAT, MODPARTS.NEW, BF/)
tools/save_tool.py repair "/ruta/NFS Underground 2/MiPerfil" --strip-mod-cars --clean-sidecars
```

El perfil debe ser el archivo `20CM` de 54,966 bytes (o la carpeta que lo
contiene). `--dry-run` muestra qué cambiaría sin tocar nada. Si existe
`GARAGE.DAT`, también se maximizan sus autos propios y se actualiza la huella
del perfil para que el juego siga cargando esos slots.
