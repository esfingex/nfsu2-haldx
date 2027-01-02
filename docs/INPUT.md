# Entrada, gamepads y `/dev/uinput`

El player `nfsu2-player` usa **SDL3** para leer teclado, ratón y gamepads. El
soporte de gamepad viene integrado en el player; AntiMicroX y `/dev/uinput`
son opcionales y solo hacen falta para perfiles/combos o inyección virtual de
teclado.

## 1. Gamepad nativo (recomendado)

- El gamepad se detecta por SDL3 al arrancar (Xbox, 8BitDo, mandos con mapeo
  SDL estándar). Se puede desactivar con `gamepad = 0` en
  `nfsu2-player.conf` o `NFSU2_GAMEPAD=0`.
- El editor gráfico de remapeo es `bin/nfsu2-input`
  (`~/.local/share/nfsu2-haldx/bin/nfsu2-input` o `build/bin/nfsu2-input`).
- Claves relacionadas en `nfsu2-player.conf`:
  - `padbuttonmap = y:6, b:0`: botón físico del gamepad → botón virtual del
    pad invitado (A/B/X/Y/LB/RB/Back/Start/LS/RS).
  - `padmap = e:A`: tecla física → botón del pad virtual.
  - `keymap = e:1c,f:3b,...`: tecla física → DIK del invitado.
  - `gamepad = 0`: ignora el gamepad físico en el player (útil si otro
    programa lo convierte a teclado).
- Para ver si el sistema detectó el mando:

```bash
ls -l /dev/input/js* 2>/dev/null
grep -A1 -E 'Name=|Handlers=' /proc/bus/input/devices | grep -i -B1 -A1 'js\|gamepad\|xbox\|8bitdo'
```

  En una sesión gráfica activa, systemd-logind suele dar ACL (`user:<usuario>:rw`)
  a `/dev/input/event*` y `/dev/input/js*`; no siempre hace falta pertenecer
  al grupo `input`. `scripts/doctor.sh` avisa si el usuario no está en
  `input`, aunque los mandos pueden funcionar igual por ACL.
- Si el mando no aparece en el player, probar `log_keys = 1` o
  `pad_debug = 1` en la config para ver eventos en `work/input.log` /
  `work/pad.log`.

## 2. AntiMicroX (opcional)

AntiMicroX convierte botones del gamepad en teclas/combos de teclado o ratón.
No es necesario si el player ya detecta el gamepad, y puede duplicar entradas
si se usa a la vez que el gamepad nativo.

Instalación y configuración:

```bash
scripts/install.sh --with-antimicrox   # instala AntiMicroX y configura uinput
# o, según la distro:
sudo pacman -S antimicrox
```

Claves de `nfsu2-player.conf`:

```ini
antimicrox_profile = config/nfsu2-haldx.gamecontroller.amgp
antimicrox_live = auto       # auto | 1 (forzar live) | 0 (forzar .amgp)
gamepad = 0                  # opcional: evitar doble entrada si AntiMicroX
                             # reenvía el mando como teclado
```

El repositorio incluye `config/nfsu2-haldx.gamecontroller.amgp` con el mapeo
recomendado para NFSU2 (A=acelerar, B=frenar, D-pad=flechas, LB=mirar atrás,
RB=SMS, Back=mapa, Start=pausa, LS=cámara, RS=reiniciar coche, X=freno de
mano, Y=nitros, Guide=bocina). `scripts/install.sh` lo copia a
`<prefijo>/share/nfsu2-haldx/nfsu2-haldx.gamecontroller.amgp` y apunta ahí la
configuración inicial; también podés editarlo con AntiMicroX y usarlo con
`antimicrox_profile = config/nfsu2-haldx.gamecontroller.amgp`.

Si el perfil `.amgp` no existe, el player simplemente ignora el lector de
perfil. Con AntiMicroX en ejecución y `antimicrox_live` activo, el player deja
de leer el `.amgp` para no duplicar teclas.

## 3. Error de `/dev/uinput`

Mensaje típico de AntiMicroX:

```text
No se ha podido abrir el archivo de dispositivo uinput
Compruebe que tiene permiso para escribir en el dispositivo: /dev/uinput
```

Hay dos causas distintas:

1. **El módulo del kernel no está cargado**. Puede existir un nodo
   `/dev/uinput` viejo, pero `/sys/class/misc/uinput` no existe, `lsmod | grep
   uinput` no devuelve nada y abrir el dispositivo falla con `ENODEV`. El
   mensaje de permisos de AntiMicroX es engañoso en este caso.
2. **Permisos**: con el módulo cargado, `/dev/uinput` puede quedar como
   `root:root 0600`; el usuario necesita grupo `input` o una ACL (`uaccess`).

Comprobación manual:

```bash
lsmod | grep uinput
cat /proc/misc | grep uinput
ls -l /dev/uinput
getfacl /dev/uinput 2>/dev/null || true
sudo modprobe uinput
```

### Configuración automática

El proyecto incluye `scripts/setup_uinput.sh` (idempotente; pide `sudo`):

```bash
scripts/setup_uinput.sh                 # módulo + udev + grupo input
scripts/setup_uinput.sh --dry-run       # solo muestra las acciones
scripts/setup_uinput.sh --no-group      # no toca el grupo input
scripts/setup_uinput.sh --user USUARIO  # usuario a agregar a input
```

Hace lo siguiente:

- escribe `/etc/modules-load.d/uinput.conf` con `uinput` para cargarlo al
  arrancar;
- escribe `/etc/udev/rules.d/99-uinput-input.rules`:

```text
KERNEL=="uinput", SUBSYSTEM=="misc", GROUP="input", MODE="0660", OPTIONS+="static_node=uinput", TAG+="uaccess"
```

- ejecuta `modprobe uinput`;
- recarga reglas y dispara el evento (`udevadm control --reload-rules`,
  `udevadm trigger --action=add --name-match=/dev/uinput`, con fallback
  `--sysname-match=uinput`);
- agrega el usuario al grupo `input` si falta.

Después de agregar el grupo hay que **cerrar sesión y volver a entrar** (o
reiniciar). El módulo y la regla udev se aplican en el momento. Para una
prueba temporal sin re-login se puede usar:

```bash
sudo setfacl -m "u:$USER:rw" /dev/uinput
```

### Integración con la instalación del juego

```bash
scripts/install.sh --with-uinput      # configura uinput
scripts/install.sh --with-antimicrox  # instala AntiMicroX + configura uinput
```

`scripts/install.sh --help` muestra las opciones. Si se usa
`--skip-input-group`, el script de uinput se invoca con `--no-group`.

### Notas y errores comunes

- `sudo udevadm trigger --name-match=uinput` falla con `Invalid argument`:
  `--name-match` espera el nombre de `/dev` (`/dev/uinput`), no `uinput`; y
  si el módulo no está cargado el dispositivo no existe todavía. Usar:

```bash
sudo modprobe uinput
sudo udevadm control --reload-rules
sudo udevadm trigger --action=add --name-match=/dev/uinput
```

- En **Wayland**, AntiMicroX suele usar `uinput` para inyectar teclas; en X11
  puede caer a XTest si `uinput` falla, pero conviene dejar `uinput`
  configurado.
- No ejecutar AntiMicroX con `sudo`: los eventos quedarían en otro usuario y
  el player no los vería.
- El gamepad nativo del player (SDL3) **no requiere `uinput`**; solo AntiMicroX
  o cualquier teclado/ratón virtual lo necesitan.
