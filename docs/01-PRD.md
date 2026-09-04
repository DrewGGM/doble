---
artifact: prd
version: 0.1.0
created: 2026-09-03
status: draft
---

# Modulador de Voz en Tiempo Real — PRD

## Overview

**Problem Statement.** Quiero cambiar mi voz en llamadas y partidas en tiempo real, y a la vez
entender por qué la voz suena como suena. Las herramientas existentes (Voicemod, Clownfish,
MorphVOX) son cajas negras: presets sin explicación y un único control de "tono" que desplaza
todo el espectro a la vez. Consecuencia medible: al bajar 5 semitonos suenas a monstruo hueco y
al subirlos suenas a ardilla — el clásico *efecto chipmunk* — porque el algoritmo mueve las
**formantes** junto con el **tono**, dos cosas que en un aparato fonador real son independientes
(el tono lo pone la vibración de las cuerdas vocales; las formantes las pone la longitud y forma
del tracto vocal). No existe una herramienta que separe ambos controles *y* te muestre en
pantalla lo que está pasando.

**Solution Summary.** Una aplicación de escritorio + plugin VST3 en C++/JUCE que descompone la
voz según el **modelo fuente–filtro**: separa en cada trama la excitación glotal (la fuente, que
lleva el tono) de la envolvente espectral (el filtro, que lleva las formantes), transforma cada
una por separado, y las recombina. Expone controles etiquetados por su significado físico
—tono, longitud del tracto vocal, aliento, micro-variación— junto a un espectro en vivo con las
formantes marcadas, para que cada slider sea observable. Corre en Windows por debajo de 35 ms de
latencia y se rutea a Discord/OBS mediante un cable de audio virtual.

**Target Users.**
- **Primario:** Andrew — habla en Discord y juegos, quiere una voz distinta que suene creíble, y
  quiere aprender audio en tiempo real y C++ en el proceso.
- **Secundario:** ninguno. La distribución a terceros es un **non-goal** explícito.

---

## Goals & Success Metrics

**Goals (ranked).**
1. Tener un modulador que uses de verdad en llamadas, sin lag perceptible y sin sonar artificial.
2. Que cada control sea físicamente interpretable — que sepas qué le estás haciendo al aparato fonador.
3. Adquirir base real de C++ y DSP en tiempo real, transferible a cualquier proyecto de audio.

**Success Metrics.**

| Métrica | Baseline | Target | Timeline |
|---|---|---|---|
| Latencia round-trip boca → cable virtual | por medir en M0 | ≤ 35 ms | fin de M4 |
| Uso de CPU (1 núcleo) | — | ≤ 15 % | fin de M5 |
| Dropouts / xruns por hora de uso continuo | — | 0 | fin de M6 |
| Naturalidad a −5 semitonos (MOS propio 1–5) | 2.0 (pitch shift ingenuo) | ≥ 3.5 | fin de M5 |
| Sesiones reales de uso en Discord | 0 | ≥ 3 / semana | 30 días tras M6 |
| Parámetros que puedes explicar acústicamente sin apuntes | 0 / 6 | 6 / 6 | fin de M5 |

La última métrica es la que convierte el objetivo de aprendizaje en algo verificable.

**Non-Goals (a nivel de resultado).**
- Sonar como **una persona concreta**. Eso es *voice conversion* neuronal (RVC, so-vits-svc): otro
  proyecto, otra tecnología, y una caja negra que no te enseña acústica.
- Ser un producto distribuible: sin instalador, sin firma de código, sin licencias, sin soporte.
- Mejorar la calidad del micrófono (cancelación de ruido, de-esser, ecualización correctiva).
- Soportar macOS o Linux.
- Procesar archivos offline. Todo es en vivo.

---

## User Stories

| ID | Historia | Prioridad |
|---|---|---|
| US-1 | Como usuario, quiero hablar al micro y que en Discord me oigan modulado, para usarlo en partidas. | P0 |
| US-2 | Como usuario, quiero bajar el tono sin sonar hueco, controlando las formantes por separado, para que la voz siga siendo creíble. | P0 |
| US-3 | Como usuario, quiero ver el espectro y las formantes en vivo, para entender qué cambia cada slider. | P0 |
| US-4 | Como usuario, quiero un límite de seguridad que corte si el DSP se vuelve inestable, para no dañarme el oído. | P0 |
| US-5 | Como usuario, quiero guardar y cargar presets, para cambiar de voz rápido. | P1 |
| US-6 | Como usuario, quiero un bypass A/B, para comparar contra mi voz real sin saltos. | P1 |
| US-7 | Como usuario, quiero añadir aliento y micro-variación, para que no suene sintético. | P1 |
| US-8 | Como usuario, quiero elegir entre menos latencia o más calidad, para adaptarme al contexto. | P2 |

---

## Scope

**In scope.** Mono in → mono out · pitch shift ±12 semitonos · formant shift independiente ±12
semitonos · mezcla de aliento · jitter de F0 · dry/wet · ganancia de salida · limitador de
seguridad · espectro en vivo con envolvente y marcadores F1/F2/F3 · lectura de F0 · presets JSON ·
targets Standalone + VST3 · Windows 11.

**Out of scope.** Procesado estéreo real (se suma a mono) · reverb, delay, EQ paramétrico ·
control por MIDI · time-stretching · cambio de género automático · supresión de ruido ·
instalador · actualizaciones automáticas · telemetría.

**Future (con razón).** Modo armonizador con varias voces simultáneas *(requiere N motores en
paralelo; primero hay que tener uno estable)* · build de macOS *(no tienes Mac)* · integración de
RNNoise *(sólo tiene sentido si el micro resulta ser el cuello de botella)* · modo susurro
*(depende de tener el detector de F0 sólido)*.

---

## Solution Design

### Functional Requirements

**Entrada/salida y formatos**
- `FR-1:` La app standalone permite seleccionar dispositivo de entrada y de salida por separado, sobre WASAPI o ASIO, y muestra la latencia reportada por el driver.
- `FR-2:` El motor opera a 44 100 y 48 000 Hz. Ante cualquier otra tasa, muestra un mensaje explícito en lugar de procesar mal.
- `FR-3:` Un único `AudioProcessor` produce dos targets: aplicación standalone y plugin VST3.
- `FR-4:` `processBlock` acepta cualquier tamaño de bloque entre 16 y 4096 muestras sin fallar y sin alterar el resultado audible.

**Motor DSP**
- `FR-5:` Análisis por STFT con ventana Hann, tamaño N configurable (1024 por defecto) y salto H = N/4, cumpliendo la condición COLA de reconstrucción perfecta.
- `FR-6:` Con todos los parámetros en identidad (pitch 0, formant 0, breath 0, jitter 0, wet 100 %), la salida reconstruye la entrada con error RMS menor que −60 dBFS.
- `FR-7:` La envolvente espectral se estima por liftrado cepstral pasa-bajos, con orden configurable (40 coeficientes por defecto).
- `FR-8:` El residuo de excitación se obtiene dividiendo la magnitud de la STFT por la envolvente estimada, con protección contra división por cero.
- `FR-9:` El desplazamiento de tono se aplica **sólo al residuo**, por phase vocoder con avance de fase corregido y bloqueo de fase por picos espectrales.
- `FR-10:` El desplazamiento de formantes se aplica **sólo a la envolvente**, reescalándola sobre el eje de frecuencia por un factor independiente del de tono.
- `FR-11:` Envolvente y residuo transformados se recombinan y se sintetizan por overlap-add normalizado por la suma de ventanas.
- `FR-12:` Se estima F0 por trama (autocorrelación normalizada) y se expone a la UI. El motor **no depende** de F0 para funcionar: en susurros y silencio degrada de forma elegante.

**Parámetros**
- `FR-13:` `pitchShift` — de −12 a +12 semitonos, paso 0.1, por defecto 0.
- `FR-14:` `formantShift` — de −12 a +12 semitonos (razón 0.5 a 2.0), paso 0.1, por defecto 0.
- `FR-15:` `breath` — 0 a 100 %. Inyecta ruido **conformado por la envolvente espectral actual**, no ruido blanco plano.
- `FR-16:` `jitter` — 0 a 100 %. Modula F0 con ruido de baja frecuencia de ±0 a ±2 %.
- `FR-17:` `dryWet` 0–100 % y `outputGain` de −24 a +12 dB.
- `FR-18:` Todo cambio de parámetro se interpola en ~20 ms para evitar zipper noise.

**Seguridad de la señal**
- `FR-19:` Cero asignaciones de memoria, bloqueos, E/S y excepciones dentro de `processBlock`. Todo se reserva en `prepareToPlay`.
- `FR-20:` Si aparece NaN o Inf en la salida, el bloque se silencia y se enciende una bandera de fallo visible en la UI.
- `FR-21:` Un limitador de picos con techo en −1 dBFS es la última etapa de la cadena y no puede desactivarse.
- `FR-22:` Un botón y un atajo de teclado de pánico silencian la salida instantáneamente.
- `FR-23:` Al iniciar el audio, o tras cualquier cambio de dispositivo, se aplica una rampa de entrada de 50 ms.

**Interfaz y visualización**
- `FR-24:` Espectro en vivo en dB con la envolvente estimada superpuesta en otro color.
- `FR-25:` Lectura numérica del F0 detectado y del F0 resultante tras el desplazamiento.
- `FR-26:` Marcadores sobre los tres primeros picos de la envolvente (F1, F2, F3 aproximados).
- `FR-27:` Bypass A/B que conmuta a la señal seca **retrasada N muestras**, para comparar sin salto temporal.
- `FR-28:` Indicadores de carga de `processBlock` (µs contra presupuesto) y contador acumulado de xruns.

**Persistencia**
- `FR-29:` Guardar y cargar presets como JSON en `%APPDATA%/ModuladorVoz/presets`.
- `FR-30:` Cinco presets de fábrica, cada uno con una descripción de **qué hace acústicamente**, no sólo un nombre.
- `FR-31:` El plugin serializa su estado completo en `getStateInformation` / `setStateInformation`.

### Edge Cases

| Escenario | Comportamiento esperado |
|---|---|
| Silencio absoluto en la entrada | Salida en silencio, sin NaN. F0 se muestra como "—". |
| Susurro (sin F0 detectable) | El motor sigue procesando la envolvente. El pitch shift no tiene efecto audible. Sin artefactos por división por cero. |
| Entrada saturada | El limitador actúa y la UI muestra aviso de clip **en la entrada**, no en la salida. |
| Cambio de sample rate o de tamaño de buffer en caliente | Se reinvoca `prepareToPlay`, se reasignan los buffers, sin crash y sin click. |
| Bloque mayor que N | Se procesan varias tramas dentro del mismo `processBlock`. |
| Bloque menor que H | Se acumula en el buffer de entrada hasta completar un salto. |
| Razón de formantes en el extremo (0.5 o 2.0) | La envolvente se extrapola con su último valor. Nunca hay índice fuera de rango. |
| Desconexión del micrófono | La app lo detecta, muestra el error y silencia. No crashea. |

---

## Technical Considerations

**Constraints.**
- Windows 11 únicamente. MSVC 2022.
- Latencia total (driver + algoritmo) ≤ 35 ms.
- Un solo hilo de audio, con prioridad de tiempo real: **no puede bloquearse jamás**.
- El desarrollador no tiene experiencia previa en C++ ni en audio. El plan debe reflejarlo.
- Licencia de JUCE: revisar antes de cualquier distribución. Para uso personal no distribuido no hay fricción.

**Integration points.** Driver de audio de Windows (WASAPI/ASIO) · cable de audio virtual
(VoiceMeeter Banana como opción principal; VB-CABLE como alternativa) · host VST3 opcional
(Reaper, OBS).

**Data requirements.** Ninguna base de datos. Estado del plugin en XML vía APVTS; presets en
archivos JSON locales. No hay datos personales almacenados, no hay red, no hay telemetría.

---

## Dependencies & Risks

| Dependencia | Estado | Impacto si falla |
|---|---|---|
| JUCE 8 (framework) | Estable, activo | Bloqueante — es la base |
| Pamplejuce (plantilla) | Activa, JUCE 8 | Medio — ahorra días de setup, sustituible |
| VoiceMeeter / VB-CABLE (ruteo) | VB-CABLE con problemas de latencia en Win11 | **Alto** — sin ruteo, no hay caso de uso |
| pluginval (validación) | Estable | Bajo |
| Catch2 (tests) | Estable | Bajo |

| Riesgo | Probabilidad | Impacto | Mitigación |
|---|---|---|---|
| El ruteo de Windows añade más de 100 ms y mata la premisa | Media | **Alto** | Spike M0: medir el round-trip real **antes** de escribir una línea de DSP. Plan B VoiceMeeter, plan C ASIO4ALL. |
| El phase vocoder suena metálico o con "phasiness" | Alta | Medio | Bloqueo de fase por picos. Comparar A/B contra `stftPitchShift` como referencia auditiva. |
| La curva de C++ frena el proyecto hasta abandonarlo | Alta | **Alto** | Plantilla con build y CI resueltos. Milestones de una semana. El primer hito es un control de volumen, no un vocoder. |
| Asignaciones de memoria ocultas en el hilo de audio provocan clicks | Media | Medio | Test automático que instrumenta `operator new` durante `processBlock`. |
| N = 1024 da 47 Hz de resolución, escaso para voz grave (F0 ≈ 85 Hz) | Media | Medio | Modo conmutable de 2048. Evaluar con voz real en M5. |
| El proyecto muere por falta de recompensa intermedia | Media | Alto | Cada milestone produce algo audible y usable ese mismo día. |

---

## Timeline & Milestones

| Hito | Descripción | Duración |
|---|---|---|
| M0 | Spike de viabilidad: entorno, ruteo y **medición de latencia** | 1 semana |
| M1 | Andamiaje: proyecto, APVTS, UI mínima, CI, test de RT-safety | 1 semana |
| M2 | Infraestructura STFT y limitador de seguridad | 1–2 semanas |
| M3 | Envolvente espectral y visualización — *el laboratorio* | 1 semana |
| M4 | Pitch shift por phase vocoder | 1–2 semanas |
| M5 | Formantes independientes — *la tesis del proyecto* | 1 semana |
| M6 | Carácter (aliento, jitter), presets, medidores | 1 semana |
| M7 | Cuaderno de acústica, README de ruteo, ADRs | 3 días |

Total estimado: 8 a 10 semanas a ritmo de proyecto personal.

---

## Open Questions

- [ ] ¿Lo quieres también como filtro VST dentro de OBS, o sólo la app standalone hacia Discord? — Owner: Andrew
- [ ] ¿Tienes interfaz de audio o micro USB/jack integrado? Determina si ASIO es viable. — Owner: Andrew
- [ ] ¿Cuántas horas por semana le puedes dedicar? Recalibra los milestones. — Owner: Andrew
- [ ] ¿Quieres que el repo sea público? Cambia las decisiones de licencia y de documentación. — Owner: Andrew
