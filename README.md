# Doble

Un *doble de voz* en tiempo real. Dos modos: sonar como **otra persona** (conversion neuronal en
GPU) o como **otro cuerpo** (DSP fuente-filtro, por debajo de 35 ms).

C++17 · JUCE 8 · Python + ONNX Runtime · Windows 11 · Standalone + VST3

| | **Modo Identidad** *(principal)* | **Modo Cuerpo** |
|---|---|---|
| Que cambia | Quien parece que habla | El tamano aparente de tu aparato fonador |
| Como | Modelo RVC en la RTX 5060 | DSP determinista, tono y formantes separados |
| Latencia | ~120-150 ms | <= 35 ms |
| Necesita | GPU + toolchain sm_120 | Nada |
| Lo entiendes | Caja negra | Entero, linea a linea |

---

> ### ⚠️ Antes de conectarte los audífonos
>
> Esto procesa audio en tiempo real y está en desarrollo. Un bug de DSP no devuelve un error:
> mete ruido a fondo de escala en tus oídos.
>
> **Prueba siempre a volumen bajo, con los audífonos fuera de la cabeza, antes de ponértelos.**
> El limitador de seguridad (`SafetyLimiter`) es la última etapa y no se puede desactivar: techo
> en −1 dBFS, silencio ante NaN/Inf, rampa de entrada de 50 ms y pánico con el botón o con Esc.
> Aun así, un limitador no sustituye a bajar el volumen.

---

## Por qué existe

El objetivo es sonar como un personaje concreto en Discord, en vivo. Eso pide conversión neuronal,
y la conversión neuronal cuesta ~150 ms — demasiado para algunos usos. De ahí el segundo modo.

El Modo Cuerpo resuelve un problema distinto y más viejo: cuando un modulador comercial te baja el
tono cinco semitonos, suenas a monstruo hueco; cuando te lo sube, suenas a ardilla. No es falta de
calidad: es que mueven *todo el espectro a la vez*.

En un aparato fonador real son dos cosas distintas:

| | Qué es | Qué lo controla aquí |
|---|---|---|
| **Fuente** | La vibración de las cuerdas vocales. Aparece como un peine de armónicos espaciados F0 Hz. | `pitchShift`, `breath`, `jitter` |
| **Filtro** | Las resonancias del tracto vocal — las formantes F1, F2, F3. Deciden si la vocal es «a» o «i», y si el cuerpo que habla es grande o pequeño. | `formantShift` |

Este proyecto las separa en cada trama de audio, le da un control a cada una, y dibuja ambas
encima del espectro para que puedas ver lo que estás tocando.

Diseño completo: **[`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md)**.

## Estado

Hitos del Modo Identidad: **N0, M1, M2, N1, N2 y N3 cerrados** en lo que se puede verificar sin
oído ni hardware; N4 con sus medidas en [`docs/dsp-notes.md`](docs/dsp-notes.md). M0 compila; el
ruteo con cable virtual y la medida de latencia de ida y vuelta son manuales. Las casillas, con lo
que queda **pendiente de verificación manual**, están en
[`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) §6.

**Pendiente de verificación manual**, porque depende del oído o de hardware que la CI no tiene:

- oír la conversión y decidir si el retardo deja conversar;
- que las costuras entre chunks no se oigan;
- reconocer al personaje en ≥ 4 de 5 voces, con tus modelos de personaje;
- la latencia de ida y vuelta boca → cable virtual, en los dos modos;
- una sesión real en Discord de al menos 5 minutos sin cortes.

| Componente | Estado |
|---|---|
| Build y CI | MSVC; formato, clang-tidy, warnings como errores, ASan, tests, pluginval nivel 10, tests de Python |
| `StftEngine`, `SafetyLimiter`, `VoiceEngine` | Modo Cuerpo por STFT (reconstrucción < −60 dBFS), limitador de −1 dBFS, rampa de 50 ms |
| `IdentityStream`, `ChunkWorker` | Troceado con contexto, plazo por chunk, costuras con fundido, caída a seco |
| `InferenceBridge`, `SharedMemoryChannel` | Memoria compartida con `doble-infer`, proceso hijo vigilado y reiniciado |
| `doble-infer` (Python) | ContentVec + RMVPE + RVC v2 en ONNX sobre la RTX 5060; descarga y exportación |
| UI | Modo, voz, tono previo, chunk, estado de la GPU, latencia, perdidos y VRAM |
| `SpectralEnvelope`, `PitchDetector`, `PhaseVocoder`, `BreathGenerator` | Sólo interfaz · M3–M6, opcionales |

## Empezar

```bash
git clone --recursive https://github.com/DrewGGM/doble.git
cd doble

# Si clonaste sin --recursive:
git submodule update --init --recursive

cmake -B build
cmake --build build --config Release
```

Requiere Visual Studio 2022 o superior con la carga *Desktop development with C++* (o sus Build
Tools) y CMake 3.22 o superior. JUCE tiene un `#error "MinGW is not supported"` explícito. Si sólo
quieres tocar el núcleo sin VS: `cmake -B build -DMV_BUILD_PLUGIN=OFF`.

El standalone queda en `build/ModuladorVoz_artefacts/Release/Standalone/Doble.exe` y el plugin en
`.../VST3/Doble.vst3`. Para que te oigan en Discord hace falta un cable virtual: ver
[`docs/routing-windows.md`](docs/routing-windows.md).

### El Modo Identidad: preparar `doble-infer`

Doble lanza por su cuenta el proceso de inferencia; sólo hay que dejarle el entorno y los modelos.
Necesita [uv](https://docs.astral.sh/uv/) y una GPU NVIDIA.

```bash
cd doble-infer
uv sync --extra cuda --extra export       # onnxruntime-gpu con CUDA 13 y el exportador
uv run python -m doble_infer.fetch        # pesos MIT, verificados por SHA-256 (la única vez que hay red)
uv run python -m doble_infer.export base  # ContentVec y la voz base a %APPDATA%/Doble
uv run python ../tools/n0-spike/check_gpu.py   # que CUDA se use de verdad
```

Cada voz es un `.onnx` en `%APPDATA%/Doble/voces`. Un modelo RVC v2 tuyo (el `.pth` de inferencia)
se convierte con `uv run python -m doble_infer.export voz MODELO.pth --nombre personaje` y aparece
en el selector al pulsar *Recargar*, sin cortar el audio. La voz base preentrenada **no es un personaje**: sirve para comprobar
que la cadena funciona.

Doble busca `doble-infer` en la carpeta del repo con la que se compiló, o en la variable de entorno
`DOBLE_INFER_DIR`. Si no lo encuentra, el Modo Identidad deja pasar tu voz seca y lo dice en la UI.

### Tests

```bash
cd build && ctest -C Release --output-on-failure
cd doble-infer && uv run pytest
```

`mv_tests` es el núcleo, `mv_plugin_tests` el `AudioProcessor` entero sin host, y `pytest` el lado
de Python con modelos ONNX sintéticos. Ninguno necesita tarjeta de sonido, GPU ni red. La sesión
en vivo contra la GPU real es aparte: `mv_tests "[live]"` (ver `tests/IdentityLiveTests.cpp`).

## Cómo trabajar en esto

El orden está en [`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) §6. Camino crítico:

0. **N0** — `python tools/n0-spike/check_gpu.py`: que CUDA se use de verdad en la RTX 5060. Lo
   que falta es tuyo: **oír** la conversión y decidir si el retardo te deja conversar.
1. **M0** — Que compile. Ruteo de Windows y **medir la latencia real** con passthrough puro.
   Ver [`docs/routing-windows.md`](docs/routing-windows.md).
2. **M1** — Andamiaje verde: CI pasando, test de RT-safety funcionando.
3. **M2** — Troceado, solape y limitador con TDD. **Sirve a los dos modos.**
4. **N1** — El puente: proceso Python, memoria compartida, hilo trabajador.
5. **N2** — Coser las costuras: crossfade, plazos, fallback a seco. *Decide si es usable.*
6. **N3** — Biblioteca de voces y conmutador de modo. **Aquí se cumple el objetivo.**
7. **N4** — Afinado de latencia y medidores.

**Opcional, en paralelo:** M3-M5 completan el Modo Cuerpo. Ya no bloquean nada — pero
`PitchDetector` de M3 también le sirve al Modo Identidad.

Cada hito termina en algo audible el mismo día.

## Las reglas que no se rompen

**Dentro de `processBlock` está prohibido:** `new` / `delete` / `malloc` · `vector::push_back` y
`resize` · `std::string` y `juce::String` · mutex y locks · E/S de archivo · `DBG()` y logging ·
excepciones · llamadas a la UI. Todo se reserva en `prepareToPlay`.

La trampa `mv::test::ScopedAllocationTrap` automatiza la primera parte, y `tests/RtRules.cmake`
busca en el código del hilo de audio locks, E/S, logging, excepciones y llamadas a la UI. Lo
que una comprobación por nombres no ve (un bucle sin cota, una llamada indirecta) se revisa a
mano contra el checklist del blueprint §4.1.

**`src/dsp/` no incluye ningún header de JUCE salvo `juce_dsp`.** Ni `AudioProcessor`, ni
`Component`, ni `String`. Es lo que permite testear el núcleo sin abrir una tarjeta de sonido.

**Nunca renombrar un `parameterID`.** Sólo añadir, con valor por defecto. Renombrar rompe en
silencio todos los presets y automatizaciones existentes.

## Documentación

| Documento | Qué contiene |
|---|---|
| [`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) | Arquitectura, baseline de ingeniería, estrategia de tests, plan de 8 hitos |
| [`docs/01-PRD.md`](docs/01-PRD.md) | 42 requisitos funcionales, casos borde, métricas, riesgos |
| [`docs/02-ADRs.md`](docs/02-ADRs.md) | Las decisiones de arquitectura, con las alternativas rechazadas |
| [`docs/dsp-notes.md`](docs/dsp-notes.md) | **El cuaderno de acústica.** Se escribe conforme avanzas |
| [`docs/routing-windows.md`](docs/routing-windows.md) | Guía de ruteo de audio y medición de latencia (M0) |

## Privacidad y uso responsable

Captura el micrófono. **Todo el procesado es local** — el modelo corre en tu GPU, no hay API en la
nube. No escribe audio a disco, no abre ninguna conexión de red, no tiene telemetría. El proceso
`doble-infer` anula los sockets al arrancar (lo comprueba un test); la única descarga es
`doble_infer.fetch`, y sólo cuando la lanzas tú. Fue una
decisión deliberada frente a usar un servicio como ElevenLabs: un modulador siempre encendido con
API en la nube significa subir cada conversación a un tercero.

Sobre clonar voces: uso personal, entre gente que sabe que eres tú. Hacer pasar una voz clonada
por auténtica es fraude y tiene exposición legal — y los personajes de ficción los interpretan
actores reales. Las grabaciones locales están en `.gitignore` para que no acaben en el repo por
accidente.

## Licencia

El repositorio es público, pero todavía no declara licencia propia: es una decisión pendiente.
JUCE tiene licencia dual GPLv3 / comercial, así que distribuir binarios exige elegir una de las
dos. Los pesos de los modelos no están en el repo: los descarga `doble_infer.fetch` de
[lj1995/VoiceConversionWebUI](https://huggingface.co/lj1995/VoiceConversionWebUI) (MIT, con la
nota de sus autores de que el uso de las voces generadas es responsabilidad de quien las usa). El
código de la arquitectura RVC adaptado en `doble-infer/doble_infer/export/` conserva su aviso MIT.
