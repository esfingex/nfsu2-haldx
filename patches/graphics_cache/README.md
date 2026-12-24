# libgraphics_cache.so — cache de thunks validado

`0001-dynamic-thunk-validate-cached-code.patch` corrige `dynamic_thunk.rs` en
el checkout Android (fuente de `libgraphics_cache.so`) para que `THUNK_CACHE`
valide los bytes del callback antes de reutilizar el `DecodedThunk` y vuelva a
decodificar si el juego reutilizó la misma VA. Exporta además
`nfs_dynamic_thunk_cache_checks_code()` para que el runtime sepa que la
librería es segura con código reutilizado.

El runtime de `nfsu2-haldx` mantiene igualmente `runtime/thunk_code_guard.h`
como defensa para builds viejas de `libgraphics_cache.so` que no exportan el
símbolo; si la librería no está presente se usa el intérprete C++ puro.

Aplicar y reconstruir (desde el checkout que contiene el crate):

```sh
git apply patches/graphics_cache/0001-dynamic-thunk-validate-cached-code.patch
cargo build --release --offline \
  --manifest-path android/app/src/main/rust/graphics_cache/Cargo.toml \
  --target-dir work/rust-target
```
