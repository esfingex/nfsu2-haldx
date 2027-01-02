# Configuración

Opciones locales de NFSU2: offsets, rutas del juego, ajustes de widescreen/HUD
y mapeos de entrada. No debe contener secretos ni assets del juego.

`nfsu2-haldx.gamecontroller.amgp` es el perfil de mando incluido (formato
AntiMicroX): mapea botones y D-pad a las teclas de NFSU2 (A=acelerar,
B=frenar, D-pad=flechas, etc.). El player lo lee directamente con
`antimicrox_profile = config/nfsu2-haldx.gamecontroller.amgp` y el instalador
lo copia a `<prefijo>/share/nfsu2-haldx/nfsu2-haldx.gamecontroller.amgp`.
