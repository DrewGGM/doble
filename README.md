# Modulador de Voz

Modulador de voz en tiempo real que separa lo que hacen las **cuerdas vocales** de lo que hace el
**tracto vocal**, y te deja mover cada uno por su lado mientras lo ves en pantalla.

C++17 · JUCE 8 · Windows 11 · Standalone + VST3 · presupuesto de latencia ≤ 35 ms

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

Cuando un modulador comercial te baja el tono cinco semitonos, suenas a monstruo hueco. Cuando te
lo sube, suenas a ardilla. No es falta de calidad: es que mueven *todo el espectro a la vez*.

En un aparato fonador real son dos cosas distintas:

| | Qué es | Qué lo controla aquí |
|---|---|---|
| **Fuente** | La vibración de las cuerdas vocales. Aparece como un peine de armónicos espaciados F0 Hz. | `pitchShift`, `breath`, `jitter` |
| **Filtro** | Las resonancias del tracto vocal — las formantes F1, F2, F3. Deciden si la vocal es «a» o «i», y si el cuerpo que habla es grande o pequeño. | `formantShift` |

Este proyecto las separa en cada trama de audio, le da un control a cada una, y dibuja ambas
encima del espectro para que puedas ver lo que estás tocando.

Diseño completo: **[`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md)**.

## Estado

**M0 — spike de viabilidad.** Nada funciona todavía, y es deliberado.

Este repositorio es el andamiaje de M1 más los tests de M2 escritos **en rojo**, como exige la
disciplina de TDD del blueprint (§5): los tests se escriben primero, se ven fallar, y luego se
implementa hasta verde.

| Componente | Estado |
|---|---|
| Build system, CI, plugin, parámetros, UI mínima | Escrito, **sin compilar todavía** |
| `StftEngine` | Stub · tests en rojo · **M2** |
| `SafetyLimiter` | Stub · tests en rojo · **M2** |
| `VoiceEngine` | Stub · tests en rojo · **M2** |
| `SpectralEnvelope` | Sólo interfaz · **M3 / M5** |
| `PitchDetector` | Sólo interfaz · **M3** |
| `PhaseVocoder` | Sólo interfaz · **M4** |
| `BreathGenerator` | Sólo interfaz · **M6** |

> **Nada de este código ha sido compilado.** Se escribió como base de partida, no como algo que
> funcione. La primera tarea real es hacer que compile — ver más abajo.

## Empezar

```bash
git clone --recursive https://github.com/DrewGGM/modulador-voz.git
cd modulador-voz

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

Espera ver rojo. Es el punto de partida correcto.

## Cómo trabajar en esto

El orden está en [`docs/00-BLUEPRINT.md`](docs/00-BLUEPRINT.md) §6. En resumen:

1. **M0** — Que compile. Montar el ruteo de audio de Windows y **medir la latencia real**
   con un passthrough puro. Ver [`docs/routing-windows.md`](docs/routing-windows.md).
   Si no baja de 35 ms, el proyecto se rediseña antes de escribir DSP.
2. **M1** — Andamiaje verde: CI pasando, test de RT-safety funcionando.
3. **M2** — `StftEngine` y `SafetyLimiter` con TDD, hasta que los tests 1, 2, 5 y 6 estén verdes.
4. **M3** — `SpectralEnvelope` y la vista del espectro. *Aquí es donde empiezas a ver la voz.*
5. **M4** — `PhaseVocoder`. Tono.
6. **M5** — Formantes independientes. **La razón de ser del proyecto.**
7. **M6** — Aliento, jitter, presets, medidores.
8. **M7** — Cuaderno y cierre.

Cada milestone termina en algo audible el mismo día.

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
| [`docs/01-PRD.md`](docs/01-PRD.md) | 31 requisitos funcionales, casos borde, métricas, riesgos |
| [`docs/02-ADRs.md`](docs/02-ADRs.md) | Las 5 decisiones de arquitectura, con las alternativas rechazadas |
| [`docs/dsp-notes.md`](docs/dsp-notes.md) | **El cuaderno de acústica.** Se escribe conforme avanzas |
| [`docs/routing-windows.md`](docs/routing-windows.md) | Guía de ruteo de audio y medición de latencia (M0) |

## Privacidad

Captura el micrófono. No escribe audio a disco, no abre ninguna conexión de red, no tiene
telemetría. Las grabaciones locales están en `.gitignore` para que no acaben en el repo por
accidente.

## Licencia

Proyecto personal, sin distribución. JUCE tiene licencia dual GPLv3 / comercial: revisar antes de
publicar cualquier binario.
