# Hunt teclado — índice de experimentos (protocolo soberano)

Método obligatorio de esta caza: **medir → decodificar → verificar → medir**.
Un experimento = un log e-NN aquí + una fila en esta tabla. El assembly solo
formula la medición; nunca concluye. Wine es el oráculo.

NOTA: el directorio original se perdió (causa sin determinar — sospecha:
installer o runtime del juego); recreado desde /tmp. Si vuelve a pasar,
revisar qué proceso toca work/.

## Confs de prueba

- `confs/e20.conf` — base original (script de Enters).
- `confs/e44.conf` — + auto_shot_ms (capturas cada 4 s).
- `confs/e62.conf` — + script Enter/M/Escape/Tab/M/Enter.

## Corridas (resumen)

| ID | Qué medía | Resultado |
|---|---|---|
| e32 | Halt de arranque ("no levanta") | Test ABI exigía live-remap con el guard restaurado — fix: completar el revert |
| e33 | Boot tras el fix | Negro tras 2 vídeos; guest a 12x lento |
| e34 | MOVIE_TRACE + 300 s | Los .vp6 se leen completos de una vez; la muerte es tras el Play del buffer |
| e37/e38 | SOUND_TRACE | Cursor DSound congelado con callback vivo (cbAgeMs 13-18) |
| e39/e40 | Restaurar libgraphics_cache.so (B13) | ✅ Intros completas con y sin el .so (A/B) |
| e42-e48 | Hunt del gate en baseline sano | gate=00/mode=0 siempre; wrappers: 0 llamadas; INPUT_ACTIVATE: negativo |
| e49/e51 | FORCE_MODE=3 | El juego sobrevive, el procesador consume (from=5c15f0), mouse responde; teclas no |
| e50 | Probe por lookup | 0 icalls a wrappers/setters |
| e52 | MSG_TRACE | WM_KEYDOWN/UP consumidos ✓ |
| e53 | Vtable scan | manager vtable=5c1060; slot+0x38=0 |
| e55-e60 | Fix layout DX3 + test | ABI check verde con expectativas DX3 |
| Wine | Cross-check (oráculo) | gate=0/mode=0 y TODO funciona; eventos DX3 idénticos; keyboard immediate nunca se lee; GetObjectInfo jamás; buffered "0 events" idle / 1497×1 con teclas |
| e62 | GETOBJ_TRACE | 0 llamadas — consistente con Wine |
| e63 | MSG_TRACE transición | 12 pares keydown/up limpios |
| e64 | Zero-fill del buffer (el pump itera 16 slots fijos y salta por dwSequence==0) | g40=0 — el zero-fill borró el guard del test (dentro de la zona zeroada) |
| e65 | Zero-fill con guard fuera de la zona | ✅ ABI verde con DX3 + zero-fill |
| e66 | Count medido | El juego pide 16 SIEMPRE (1/16, 2/16); zero-fill de 16 slots ✓; clamp del memset (el count puede venir sin inicializar — el test de consumo pide UINT32_MAX) |
| e67 | sub_0075D8E0 decodificada | Helper CRT de rangos de byte — NO procesa teclas; callejón documentado |

## Barrido de modos forzados (2026-12-06, cierre)

| Corrida | Fuerza | Resultado (usuario) |
|---|---|---|
| 1-5 | NFSU2_FORCE_MODE=1,2,3,4,5 + INPUT_ACTIVATE | ❌ Ninguna: M/Escape/Tab no actúan en ninguna |

**Conclusión medida:** el modo NO es el freno. La cadena completa
(entrega byte-perfecta → pump marca los eventos → procesador de modo
consume) funciona y las acciones no disparan. La pieza restante: el
despacho de las acciones aguas abajo del consumidor, o — la pista
principal — **la vía por mensajes**: bajo Wine las action keys funcionan
con el buffered canalizado a eventos de secuencia≠3/4 (que el juego
ignora), o sea que ahí trabajan por WM_KEYDOWN→WNDPROC. En el nuestro los
WM_KEYDOWN llegan al WNDPROC (medido, ×84) y no actúan. La próxima
lectura: el caso 0x100 del WNDPROC (sub_005CCD60) — qué hace con la
tecla y qué condición corta (el foco/activación del guest es la
sospechosa principal: los flags medidos quedaron 01/00, no 01/01).

Pista de retoma: la rama gate==0 del pump (L_5C18C4): edi=buffer+8,
stride 0x14, lee [edi-0xC] y [edi], compara [edi] con 3/4. Bajo Wine los
eventos llevan dwData=0x80 igual que los nuestros y ahí funciona, así que
el cmp 3/4 no filtra el flujo principal; el flujo normal cae en
sub_0075D8E0 (helper CRT — callejón). La próxima lectura debe partir de:
qué hace el pump con el evento DESPUÉS de sub_0075D8E0 (L_5C1947 en
adelante) y dónde queda el evento procesado; y contrastar esa zona con
el flujo bajo Wine (+msg) durante una pulsación real de M.

## Sesión 2 (2026-12-06 tarde) — activación + cycling

| ID | Qué medía | Resultado |
|---|---|---|
| e68 | Flags de activación [0x82B884]+0x14/0x15 en el log de entregas | **act=00/00 TODA la sesión** — el juego cree la ventana inactiva; ee/ee = objeto sin registrar |
| e69 | INPUT_ACTIVATE=1 + flags | La secuencia se encola pero los flags siguen 00/00 — el WNDPROC no los pone (o los pone en otro objeto; ver el call site del WNDPROC 0x5CCDD1: pasa los args (1,-1) y el ecx queda del contexto del mensaje) |
| e70 | KEYDELIVERY_TRACE (todas las teclas) durante reposo + driving + M | Pendiente — el usuario ejecuta el binario del lab; mide el patrón del cycling adelante/atrás |

Síntoma del usuario (build experimental): los botones "pegados, como
apretándose adelante/atrás muy rápido" — cycling de las teclas de manejo.
El log de entregas solo registraba 4 teclas (01/0f/1c/32): el cycling era
invisible. e70 lo hace visible.

## LA PRUEBA A/B DEL USUARIO (la medición más importante del día)

| Build | Manejo (WASD/flechas) | M/Esc/Tab |
|---|---|---|
| funcional (layout viejo {key@+0, state@+4}) | ✅ **FUNCIONA** | ❌ |
| experimental (layout DX3 + type 3/4) | ❌ el coche NO mueve | ❌ |

**Conclusión (por prueba del usuario, no por deducción):** el layout
DX3 era un error mío — el juego procesa la entrega de `funcional`
(tecla en el campo +0, estado en el +4): el manejo funciona con ella.
Todo el análisis DX3 (incluidos el "vuelto loco" y el cycling de
adelante/atrás) fueron bytes mal puestos por mi entrega, no bugs del
juego. El zero-fill y el mapeo de tipos: innecesarios y dañinos.

## La única pieza real que queda

M/Esc/Tab funcionan bajo Wine **por la vía de mensajes**
(WM_KEYDOWN→WNDPROC), no por el buffered (allí el juego ignora los
eventos cuyo sequence≠3/4). En el nuestro los WM_KEYDOWN llegan al
WNDPROC (medido ×84) y no actúan. La caza continúa en
`caza-mensajes` (desde funcional, la entrega intacta): decodificar el
caso 0x100 del WNDPROC — qué condición corta la acción (el foco/estado
de activación del guest, sospechoso principal).

## LA DECODIFICACIÓN QUE CIERRA LA CAZA (2026-12-06 noche, e85-e86)

### El protocolo real del juego (decodificado en gen/, confirmado en vivo)

El pump del teclado (sub_005C1840) lee cada slot de 20 bytes como
DIDEVICEOBJECTDATA_DX5: `dwOfs@+0, dwSequence@+4, dwTimeStamp@+8,
dwData@+0xC, uAppData@+0x10`. Con dwSequence≠0 (evento presente):
`[pumpobj+8]:[+C] &= ~(1 << uAppData)` — CONSUME el bit `uAppData` del
par de flags 64-bit del objeto. uAppData = el action-id que el propio
juego asigna en su SetActionMap (medido: mapa de manejo user=1 acel,
2 freno, 3 izq, 4 der — por eso el caso especial id==3||4 marca
[0x870785]=1, "cambiaron los ejes de dirección"). El dispatcher
sub_005CF220 hace `0x86EAF0/4 &= [pumpobj+8]/[+C]` (la máscara global
de acciones habilitadas del estado) — el consumidor final lee esos
globales. El WNDPROC (sub_005CCD60) IGNORA M/Esc/Tab (tabla 0x5CD038:
M→idx5→solo chequea Ctrl→return; Esc/Tab fuera de rango): la vía de
mensajes estaba MUERTA para las action keys — todo va por el buffered.

### El defecto (e85, medido en vivo con slot-dump)

Nuestra entrega ponía `{offset,data,time,sequence,user}`: el key-up
(data=0x00) caía en el campo dwSequence (+4) → el juego lo leía como
"slot vacío" y RE-ENCIENDÍA el bit que el down había consumido:
`down→7fffffff, up→ffffffff` — el AND global nunca veía el bit apagado.

### El fix (e86, verificado en el walk del juego)

`struct InputBufferedEvent {offset,sequence,time,data,user}` — el
layout de DirectInput real (seq≠0 siempre; data 0x80/0x00 en +0xC;
action-id en +0x10). Test de arranque actualizado al layout nuevo
(expectativas de presencia por sequence≠0, el contador no se resetea).
En el walk: `down seq=15→limpia bit31; up seq=16→limpia de nuevo;
pump8 queda 7fffffff` ✓✓. La señal ya llega al dispatcher.

### Pendiente (si M aún no dispara con el fix)

El despacho final: el path state==19 del dispatcher (L_005CF317 en
sub_005CF220) y quién re-arma los globales 0x86EAF0/4 (los setters
L_005CFDCA/L_005D0511). La señal ya fluye; medir con el usuario.

## EL LOOP INFINITO Y LA VERDAD DEL PROTOCOLO (e87-e88)

El usuario reportó: loop infinito de teclas al entrar al menú. Causa
exacta decodificada: el consumidor sub_005CF320 SOLO re-arma los pump
flags ([obj+8]/[+0xC]=0xFFFFFFFF) en el path state==19; en menús no
re-arma nadie. Con el action-id en uAppData, down+up consumían el bit
de acción y el consumidor de menús lo re-disparaba cada frame.

La verdad (e88): bajo DirectInput real uAppData=0 — todos los eventos
consumen SOLO el bit 0 del par de flags (el "hubo eventos"); los bits
de acción (1..62) del global 0x86EAF0/4 los instalan los setters por
pantalla y el consumidor las lee por SNAPSHOT (GetDeviceState), no por
eventos. Fix: uAppData=0 en la entrega (e88 verificado: pump8 queda
fffffffe tras press+release, bits de acción intactos, sin loop).

CONSECUENCIA PARA LA CAZA: la entrega buffered ya no es el eslabón roto
de las action keys — M/Escape/Tab bajo real DI se despachan por el
SNAPSHOT (case 9, intacto y verificado byte-a-byte por el test de
arranque). Si M sigue muerta, la pieza es el consumidor del snapshot:
el path state==19 de sub_005CF320 ([ecx+0x20], [edx+0x78] con
edi*0x148+0x86f348) y quién llena las máscaras por pantalla
(setters L_005CFDCA/L_005D0511).

## LA CADENA COMPLETA DEL DESPACHO (e90-e93, cierre de sesión)

La cadena del input del juego, decodificada y verificada con probes:

| Eslabón | Estado en nuestro runtime | Evidencia |
|---|---|---|
| Entrega buffered {ofs,data,time,seq,uAppData} | ✓ CORRECTA (el layout original — Wine queue_event lo confirma) | e89 ABI + walk |
| Walk del pump (sub_005C1840): down limpia / up re-arma el bit uAppData | ✓ | e89 PUMP (bit31 7f↔ff) |
| Dispatcher (sub_005CF220): eaf0/4 &= pumpflags | ✓ CORRE | e91 MASK: eaf0=fffffff5 (ejes de manejo!) |
| Mask global con el bit de M | ✓ SOBREVIVE | e92 MASK2: eaf4=bfffffff |
| Despachador (sub_0057B0B0, llamado desde 0x00580A80 con los 2 handlers 0x8655A0+) | ✓ CORRE y VE la máscara | e92 DISPATCH: eaf4=bfffffff |
| **MODO DE ENTRADA** | ✗ **QUEDA EN 0 — NADIE LO SETEA** | e92: 15173×modo=0 (4×1, 1×f) |
| El setter del modo: sub_004ACE00 (bloque 0x4ACFC0, recomp_0012) — escribe gate 0x870768 Y modo [obj*0x370+0x874F7C] con la tabla [0x8364EC]→0x835938 | ✗ **NUNCA CORRE** | e93: 0 MODESET |

El despachador procesa las acciones DEL MODO ACTIVO — con modo=0 no hay
tabla de acciones de la pantalla → M/Escape/Tab muertas aunque toda la
señal fluye hasta el despachador. El modo lo setea la ACTIVACIÓN DE
PANTALLA (los wrappers del frontend — llamados por icall computado:
0x004ACE00 no aparece como puntero en el EXE estático).

EL CAMINO QUE QUEDA (una sola pieza): la activación de pantalla que
debe llamar a los wrappers. Pistas del milestone doc: los objetos de
pantalla viven en 0x874C40+ (stride 0x370) con sus vtables; el
iniciador sub_005C0F90 corre (g764=1 medido) pero no enciende el modo;
"forcing the gate alone crashes" (el modo 0 no tiene pantalla-handler).
Siguiente medición: ¿las vtables de los objetos de pantalla están
inicializadas en nuestro runtime? (columna guest-thread en el log de
entregas — nunca desde el host).

## EL SISTEMA DE PANTALLAS NO CREA PANTALLAS (e94-e96, cierre)

El experimento del usuario (forzar el modo del despachador con
NFSU2_FORCE_DISPATCH_MODE=1 y =3) no despachó Escape. Pero el e94
reveló el diseño real: el modo 3 (¡el del mundo libre!) LLEGA al
despachador alternando con 0 frame a frame — y el despachador exige
32 frames de persistencia (debounce [handler+0x1C0]) antes de
instalar: el oscilado 3↔0 lo anula.

La estructura del sistema de pantallas decodificada:
- sub_004CB250 = el CLEAR (gate=0, modo=0 con la tabla 0x836248) — SÍ corre (por eso el modo vuelve a 0)
- sub_004ACE00 = el SET (gate+modo con la tabla 0x835938) — su caller directo es sub_004ECD10 (el activador de pantalla, hashes de recursos 0x8BAB66EF etc.)
- sub_004ECD10 lo llama sub_004F92E0 (¡crea el objeto de pantalla de 348 bytes con sub_00575620 y activa!)
- sub_004F92E0 NO TIENE callers estáticos: se invoca por PUNTERO (la vtable del sistema de pantallas)
- El init del sistema (sub_004F73E0) corrió UNA sola vez y llamó a sub_004ECC80 (un frame SEH vacío que no encadena a nada)

e96 (trace del chokepoint recomp_lookup, 1185 targets únicos): NINGUNA
icall a 004f92e0/004ecd10/004ace00/005c2100 en toda la sesión. EL
SISTEMA DE PANTALLAS JAMÁS CREA NI ACTIVA PANTALLAS en nuestro runtime.

LA PIEZA ÚNICA RESTANTE: el gestor de pantallas no crea pantallas —
la creación (sub_004F92E0) se invocaría por puntero y jamás llega.
Siguiente ángulo: ¿quién debería invocarla (la máquina de estados del
frontend — los objetos 0x874C40/0x8655A0 y sus tablas de callbacks) y
qué estado falta para que el flujo llegue ahí?

## EL DEBUGGER DE VSCode/GDB CONFIRMA: EL SISTEMA DE PANTALLAS ESTÁ MUERTO (gdb-watch + gdb-wp2)

Con hardware watchpoints (gdb batch, base=0x7ffedc000000, SCREEN-IDX=0)
sobre g764 (0x870764), el gate (0x870768) y el modo del handler
(0x8655A0+0x1B8), durante toda la sesión (boot, menús, mundo abierto,
M/Escape/Tab por script y del usuario, flechas):

- g764: CERO escrituras post-init → el modo global queda clavado en 1
- gate: CERO escrituras → el CLEAR (sub_004CB250) jamás corrió
- handler+0x1B8: UNA escritura (val=1) — el install del modo 1 por
  sub_0057B0B0 en el arranque, callstack: 0057B0B0 ← 005809C0 ← 005811C0
  ← 00580E00 ← (guest entry)

CORRECCIÓN IMPORTANTE: el "modo 3 oscilante" del e94 era un artefacto de
mi probe leyendo slots equivocados del caller — el arg1 real del
despachador es SIEMPRE 1 (e97, 14314 filas: ebx=00000001). El
oscilado 3↔0 no existe.

CONCLUSIÓN FINAL DE LA CAZA: la señal de M/Escape/Tab llega completa
hasta el despachador (máscara con los bits consumidos verificada), pero
el sistema de pantallas NUNCA actualiza el modo (ni crea pantallas:
004F92E0/004ECD10/004ACE00/005C2100 = 0 icalls en e96) — el handler
queda congelado con el set de acciones del modo 1 y las acciones del
mundo abierto (M=62, Esc=34, Tab=33) no están instaladas.

LA ÚNICA PIEZA RESTANTE: el disparador que crea/activa pantallas
(sub_004F92E0, invocado por puntero desde la máquina de estados del
frontend). Investigar qué condición/estado del juego dispara esa
llamada bajo Windows real y por qué no se cumple en nuestro runtime.

## EL LECTOR DUAL EN VIVO Y EL PATRÓN LOW/HIGH (cierre del día)

Lector sin breakpoints por /proc/<pid>/mem (el mismo instrumento para
ambos procesos — el dual reader lanza ambos como hijos para el permiso
ptrace): los campos estáticos del input son IDÉNTICOS entre el juego
real bajo Wine y nuestro runtime:
  estado0=13 (19), estado1=0, g764=1, gate=0, pump33C=0,
  eaf0=ffffffff, eaf4=ffffffff, hB8=1, screen=0

Y en el lab jugando: eaf0 oscila a fffffff7/fffffff5/fffffffb — ¡los
bits de las ACCIONES DE MANEJO (ids 1-4, LOW dword) fluyen al
despachador y despachan (el coche maneja por esa vía!) mientras los
bits de M=62/Esc=34/Tab=33 (HIGH dword) llegan (eaf4=bfffffff
medido) y NO despachan. PATRÓN CONFIRMADO EN VIVO: low-dword
funciona, high-dword no.

EL ORÁCULO (gdb en Wine, cuidado: los watchpoints y backtraces NO
funcionan en WoW64 — solo breakpoints simples): el sistema de
pantallas nunca corre en el real TAMPOCO (0 hits en crear/activar/
set-modo), el estado del input nunca transiciona en el real TAMBIÉN
(0 escrituras), y el despachador 0x5CF220 corre desde el mismo
orquestador (0x5cfdff). NUESTRO RUNTIME ES IDÉNTICO AL REAL EN TODA
LA CADENA ESTÁTICA.

LA PIEZA RESTANTE REFORMULADA: el filtro que deja pasar los bits LOW
y descarta los HIGH está en el LOOP DE ACCIONES del despachador
(L_0057B1B4+ en sub_0057B0B0, recomp_0025) o en los DATOS instalados
por sub_00572210 (las tablas del modo). Siguiente medición: gdb en
Wine, break *0x572210 (el install) — con qué datos instala el real;
y decodificar el loop L_0057B1B4 completo (el filtro por bit).

## LA INYECCIÓN EN MEMORIA Y EL MEcanismo FINAL (e104-e110, cierre)

Con el inyector (/proc/pid/mem writes, el lector-injector como PADRE del
player — dual3/inject4 en /tmp/opencode/keytab/):

1. El SNAPSHOT (b7e*←eaf*, rearm eaf*=-1) corre en AMBOS juegos: hbreak
   *0x5CFD89 golpeó en el real (1 hit al jugar) y el probe in-gen
   mostró 4803 B7E0-WRITEs en el lab. En el boot copia ffffffff.
2. El ORQUESTADOR es idéntico en ambos: arg1=0 (teclado, flujo completo)
   y arg1=1 (salida temprana) — 3813 veces cada uno.
3. Durante el juego del lab, el snapshot copia los bits LOW:
   eaf0=7fffffff (Enter) → dfffffff (steer-left). eaf4 SIEMPRE ffffffff
   (los bits HIGH de M/Esc/Tab nunca llegan al snapshot en el nuestro).
   EN EL REAL: w_eaf4=bfffffff apareció al presionar M.
4. INYECCIÓN del bit de ESC (34→ b7e4 bit 2 — ¡la primera inyección fue
   al dword equivocado b7e0, corregida!) con el lab en el mundo abierto:
   NO abrió la pausa. El bit-tester (sub_00571B10) devuelve res=1 SIEMPRE
   para la entrada idx=0x22, pulsada o no.
5. LOS CALLBACKS del despachador (CB trace): 005795c0, 00571c70,
   00571cc0, 00571bd0 — todos reciben eax=0086eaf0 (la MÁSCARA ACTUAL),
   con las entradas (esi) en el heap (10e9d6xx, stride 0x24).
   CERO eventos ax!=0 durante el pulso.
6. sub_005795C0 decodificado parcialmente: lee byte[entrada+0x15]
   (índice ×0x2C — ¡la tabla de bloques del modo!), byte[bloque+0x30],
   y hace el bit-test sobre la máscara arg — con el resultado en
   [esp+0x1C] y lógica posterior (¡la máquina de estado por modo!).

EL ESTADO DEL MECANISMO: el tester básico (sub_00571B10) usa el PREV
(0x86B7E0/4); los callbacks completos (005795C0/00571CC0) usan la
MÁSCARA ACTUAL (0x86EAF0) + el estado por modo del bloque 0x2C. La
res=1 constante del ESC apunta a que el estado por modo (byte
[bloque+0x30]) decide, no el bit del prev.

SIGUIENTE PASO: decodificar sub_005795C0 COMPLETO (el tail después del
[esp+0x1C]) — el filtro por modo/estado que traga el evento; y comparar
byte[bloque+0x30] real vs lab (el dual reader ya puede: los bloques viven
en el heap del handler, base = arg del callback).

## LA INYECCIÓN GENERA EVENTOS — EL CONSUMIDOR DEL BUFFER ES LA ÚLTIMA PIEZA (cierre 2026-12-07)

Inyección del bit de ESC en la MÁSCARA ACTUAL (eaf4 bit 2 — el campo que
los callbacks leen): el pulso generó EVENTOS REALES — el trace CB mostró
ax=0094 (callback 00571c70, entrada 10e9d33c) y ax=ffab (00571cc0,
entrada 10e9d72c) justo tras el pulso. El juego no mostró nada: los
eventos se generan y se guardan en el buffer 0x865980, pero el
CONSUMIDOR del buffer no los despacha en nuestro runtime.

LOS CONSUMIDORES DEL BUFFER (decodificar a continuación):
  0x00580AEE, 0x00580C4F, 0x00580D20, 0x00580D6E (recomp_0025.c — el
  bloque del input manager 0x580xxx). Leen 0x865980 (el puntero de
  buffer) y 0x865984/0x865988.

LA CADENA COMPLETA MEDIDA Y VIVA hasta el buffer:
  entrega ✓ walk ✓ máscara ✓ callbacks ✓ eventos ✓ buffer ✓
  → consumidor ✗

## INYECCIÓN DIRECTA AL BUFFER DEL CONSUMIDOR — SIN EFECTO (cierre final)

Inyección del evento ESC directamente en el buffer del consumidor
(count=1 en 0x865980, evento {0x2200, extra=0} en 0x865984 — el formato
exacto decodificado del lector 0x00580B10): el consumidor NO lo despacha.
La llamada final sub_0057D5B0(paquete, 0x13, 2) consulta la tabla
0x7FB440 (byte [edi*12 + 0x7FB440] con edi=2) — si ese byte es 0, el
despacho se salta. ESA TABLA es el siguiente objetivo: ¿está vacía en
nuestro runtime porque el sistema de pantallas no la inicializó?

LA CADENA COMPLETA AL CIERRE:
  entrega ✓ walk ✓ máscara ✓ callbacks ✓ eventos ✓ buffer ✓
  → consumidor lee ✓ (formato decodificado: {u16 valor, u8 extra})
  → sub_0057D5B0 → tabla 0x7FB440 ✗ (¿vacía? — por decodificar)

El próximo paso es decodificar la tabla 0x7FB440 (¿quién la llena, con
qué valores, y por qué en el real funciona) — con los instrumentos ya
montados (inyección directa por /proc/pid/mem, dual reader, gdb WoW64).

## EL JOYLOG NO ES EL DESPACHO — A/B DIRECTO (2026-12-09)

Lectura por /proc/pid/mem (lector externo, nunca el thread del host):
- Lab en el menú con la máscara cambiando: 0x8650C8=0, 0x8650D4=0,
  0x8650DC=0, 0x865980=0.
- Juego real bajo Wine (0-120 s, DXVK native): 0x8650C8=0, 0x8650D4=0,
  0x8650DC=0; 0x865980 oscila (0→3→0→1). El flag de init y el manager
  son CERO EN AMBOS: el consumidor 0x580B10 (joylog) no es la vía.
- La tabla 0x7FB440 está inicializada en el lab (8 entradas × 12 bytes,
  34/96 bytes no-cero). El byte [arg3*12+0x7FB440] es el contador de
  repetición, no un gate: sub_0057D5B0 siempre llama a sub_00573020.
- Los strings 0x7A09BC/0x7A09D0 son "CaptureJoylog.jlg"/"ReplayJoylog.jlg":
  todo ese bloque es el sistema de replay.

WNDPROC (sub_005CCD60): la jump table de WM_KEYDOWN (0x5CD038/0x5CD020)
solo atiende VK_END/HOME/LEFT/UP/RIGHT/DOWN (0x23..0x28); el resto cae al
default que solo compara VK_CONTROL (0x11). M/Esc/Tab NO pasan por ahí.

CADENA REAL:
- Productor sub_0057B0B0 (0x57B1F9-0x57B219): recorre las entradas de
  acción ([0x8655A0+device*0x1C8]), llama [entry+0xC]; si el retorno
  empaquetado es no-cero, escribe en 0x865984 (stride 12):
  {u16 (state<<8)|code, u8 device, u8 code, handler=[entry+0x10],
   userdata=[entry+0x14]}.
- Consumidor 0x580D20 (sub_005809C0): escribe el estado en
  0x865658[device*0x1C8+code] y llama handler(device, code, ...) en
  0x580D69 si el handler no es nulo.

SIGUIENTE: probes guest-thread en 0x57B1D1/0x57B1DE (entrada + retorno)
y en 0x580D30 (evento + handler + call); medir free roam lab vs Wine
pulsando M/Esc/Tab.

## GDB SOBRE EL JUEGO REAL — EL HANDLER DE ESCAPE (2026-12-09, cierre)

Breakpoint simple en 0x571A20 (handler de Escape) con gdb adjunto al
proceso Wine (shim LD_PRELOAD con PR_SET_PTRACER_ANY, porque Yama=1):
primer hit en free roam con `ret=0x580d6b` (el consumidor), arg1=0,
arg2=1. En ese momento gate(0x870768)=0 y mode(0x874F7C)=0: el overlay
real NO usa el gate/modo viejos. gdb cae al continuar (bug WoW64: rip
0xffff805f...); capturar con stop-at-hit y matar es la vía segura.

El A/B de la lista de acciones de carrera (Wine, mismo harness de lectura
/proc/pid/mem) es IDÉNTICO al nuestro entrada por entrada (Escape code
0x01 b12=87 handler 0x571a20; manejo 0x8f..0xae b12=64/65). El juego real
tampoco tiene entradas de M/Tab: mapa/pausa son del overlay de frontend.

ÚNICO HUECO: el binding de estado tecla→bit que registra el overlay; el
callback de Escape devuelve 0 en nuestra carrera. Próximo experimento:
loguear los 4 args del callback del productor (0x57B1D1) para la entrada
de Escape y diffear el bit 87 lab vs Wine (stop-at-hit en Wine).

## ESCAPE SINTÉTICO EN EL CONSUMIDOR — SIN EFECTO (2026-12-09)

Hook temporal en el consumidor 0x580D20: al pulsar Escape en free roam
(flag host de setGuestKey, gateado a la lista de carrera por el código
0x8f) inyecta el evento real {0x0101, dev 0, code 1, handler 0x571A20,
user 0} en 0x865980. El log confirmó la inyección (5×), pero la pausa no
abrió. El evento es el mismo que el real y el consumidor lo procesa por
la misma ruta; el handler solo escribe 0x864788. La pantalla de pausa la
activa el sistema de pantallas/overlay, que sigue muerto en nuestro
runtime. Hook revertido; el fix real es la activación del overlay.
