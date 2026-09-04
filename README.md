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
> El limitador de seguridad (`SafetyLimiter`) todavía **no está implementado**.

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

**N0 — spike neuronal.** Nada funciona todavía, y es deliberado.

Este repositorio es el andamiaje de M1 más los tests de M2 escritos **en rojo**, como exige la
disciplina de TDD del blueprint (§5): los tests se escriben primero, se ven fallar, y luego se
implementa hasta verde.

| Componente | Estado |
|---|---|
| Build system, CI, plugin, parámetros, UI mínima | **Compila y la CI está verde** (MSVC / VS 18 2026) |
| `StftEngine` | Stub · tests en rojo · **M2** |
| `SafetyLimiter` | Stub · tests en rojo · **M2** |
| `VoiceEngine` | Stub · tests en rojo · **M2** |
| `SpectralEnvelope` | Sólo interfaz · **M3 / M5** |
| `PitchDetector` | Sólo interfaz · **M3** |
| `PhaseVocoder` | Sólo interfaz · **M4** |
| `BreathGenerator` | Sólo interfaz · **M6** |
| `InferenceBridge` (Modo Identidad) | Sin escribir · **N1** |
| `doble-infer` (Python) | Sin escribir · **N1** |
| `tools/n0-spike/check_gpu.py` | **Listo para ejecutar** — es tu siguiente paso |

> **Compila, pero no hace nada todavía.** La CI construye el VST3 y el standalone y ejecuta los
> 12 tests. Ocho de ellos están rojos por diseño, marcados `[!mayfail]`: TDD escribe el test
> primero. Al implementar cada componente se quita el tag y el test pasa a proteger de regresiones.
>
> **Necesitas Visual Studio 2022 o superior** con la carga *Desktop development with C++*. JUCE
> tiene un `#error "MinGW is not supported"` explícito, así que el MinGW de WinLibs no sirve. Si
> sólo quieres tocar el núcleo DSP sin instalar VS: `cmake -B build -DMV_BUILD_PLUGIN=OFF`.

## Empezar

```bash
git clone --recursive https://github.com/DrewGGM/doble.git
cd doble

# Si clonaste sin --recursive:
git submodule update --init --recursive

cmake -B build
cmake --build build --config Debug
```

Requiere Visual Studio 2022 o superior (carga de trabajo *Desktop development with C++*) y
CMake 3.22 o superior. Si tienes varias versiones de Visual Studio y quieres fijar una:
`cmake -B build -G "Visual Studio 17 2022" -A x64`.

Ejecutar los tests:

```bash
cd build && ctest -C Debug --output-on-failure
```

Verás 12/12 en verde, pero ocho de ellos reportan su fallo por dentro — son los `[!mayfail]`.
Ese es el punto de partida correcto de TDD.

## Cómo trabajar en esto

El orden está en [`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) §6. Camino crítico:

0. **N0** — *Empieza aquí.* `python tools/n0-spike/check_gpu.py`. Verificar que CUDA carga de
   verdad en la RTX 5060 (Blackwell rompe el `onnxruntime-gpu` oficial). Luego instalar
   w-okada/voice-changer y **oír** RVC para decidir si 150 ms te sirven. **2-3 horas.**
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

El test `mv::test::ScopedAllocationTrap` automatiza la primera parte. El resto se revisa a mano
contra el checklist del blueprint §4.1.

**`src/dsp/` no incluye ningún header de JUCE salvo `juce_dsp`.** Ni `AudioProcessor`, ni
`Component`, ni `String`. Es lo que permite testear el núcleo sin abrir una tarjeta de sonido.

**Nunca renombrar un `parameterID`.** Sólo añadir, con valor por defecto. Renombrar rompe en
silencio todos los presets y automatizaciones existentes.

## Documentación

| Documento | Qué contiene |
|---|---|
| [`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) | Arquitectura, baseline de ingeniería, estrategia de tests, plan de 8 hitos |
| [`docs/01-PRD.md`](docs/01-PRD.md) | 42 requisitos funcionales, casos borde, métricas, riesgos |
| [`docs/02-ADRs.md`](docs/02-ADRs.md) | Las 7 decisiones de arquitectura, con las alternativas rechazadas |
| [`docs/dsp-notes.md`](docs/dsp-notes.md) | **El cuaderno de acústica.** Se escribe conforme avanzas |
| [`docs/routing-windows.md`](docs/routing-windows.md) | Guía de ruteo de audio y medición de latencia (M0) |

## Privacidad y uso responsable

Captura el micrófono. **Todo el procesado es local** — el modelo corre en tu GPU, no hay API en la
nube. No escribe audio a disco, no abre ninguna conexión de red, no tiene telemetría. Fue una
decisión deliberada frente a usar un servicio como ElevenLabs: un modulador siempre encendido con
API en la nube significa subir cada conversación a un tercero.

Sobre clonar voces: uso personal, entre gente que sabe que eres tú. Hacer pasar una voz clonada
por auténtica es fraude y tiene exposición legal — y los personajes de ficción los interpretan
actores reales. Las grabaciones locales están en `.gitignore` para que no acaben en el repo por
accidente.

## Licencia

Proyecto personal, sin distribución. JUCE tiene licencia dual GPLv3 / comercial: revisar antes de
publicar cualquier binario.
