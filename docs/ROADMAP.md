# Hoja de ruta

"Listo" significa que funciona en el player Linux (SDL3 + DXVK Native) y tiene
un gate de verificación o evidencia de QA.

## v0.1 — Esqueleto del cartucho

- [x] Biblioteca de cartucho con descriptor C de haldx.
- [x] Validación de `game_root` y `SPEED2.EXE`.
- [x] C liftado y artefactos en `gen/`/`work/` (ignorados).
- [x] Frontera de build con `find_package(haldx)`.
- [x] Smoke check con `haldx-console` (`scripts/check.sh`).

## v0.2 — Slice vertical y separación

- [x] Compilar `gen/` dentro del cartucho (`nfsu2_guest`).
- [x] Arrancar el invitado con `connectGuestRuntime()`.
- [x] HLE de archivos y registro para los módulos que importa el juego.
- [x] Puente D3D9 → DXVK en `haldx::d3d9`; el cartucho headless se detiene en
      el límite D3D9 y `haldx` ejecuta el player con ventana.
- [x] Hilo worker para el invitado y loop SDL3 en el hilo principal.
- [x] HLE genérico, port kit, host SDL3, headers de runtime y tools de lift en
      `haldx`; `GameProfile` estándar en `runtime/guest_profile.cpp`.
- [ ] Mover el bootstrap PE/dispatch restante a `haldx` (opcional, refactor
      grande).
- [ ] `init` headless sin bloquear (el player ya usa worker).

## v0.3 — Gráficos, audio e input

- [x] Backend D3D9 → DXVK Native (`haldx::d3d9`).
- [x] Audio de escritorio: `PcmMixer` + salida SDL3.
- [x] DirectInput sobre el host SDL3: teclado → DIK, eventos bufferizados y
      perfiles `.amgp`.
- [x] Front-end renderizado: título, menús y selección.
- [ ] Audio/input Android.

## v0.4 — Jugable

- [x] Intros, menús, mundo libre y carrera.
- [ ] Cierre/reapertura limpia de pausa, mapa y SMS nativos (FEng) y submenús.
- [ ] Paridad visual contra el original Wine+DXVK (post-proceso, MSAA, crowd).
- [ ] Entrada al garaje y reflejos.
- [ ] Comparativa general con el oráculo Wine/Windows.

## v0.5 — Extras de NFSU2

- [ ] Coches regionales (Peugeot 106, Opel Corsa).
- [x] Widescreen, minimapa y velocímetro.
- [ ] Layouts de gamepad/táctil (ya se leen perfiles `.amgp` y remaps).

## Plataformas futuras

- [ ] Android: backends de audio/input y build propio.
- [ ] Windows: build y backends de plataforma.
