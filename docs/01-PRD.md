---
artifact: prd
version: 0.2.0
created: 2026-09-03
updated: 2026-09-04
status: draft
---

# Doble — PRD

> **Revisión 0.2.0 · 2026-09-04 — cambio de alcance aprobado.**
>
> El objetivo principal pasa a ser **clonado de voz en tiempo real** (Modo Identidad). El
> modulador DSP original se conserva como **Modo Cuerpo**: la única opción por debajo de 35 ms, y
> la fuente de la infraestructura de audio que ambos comparten.
>
> Razonamiento completo en [ADR-006](02-ADRs.md) y [ADR-007](02-ADRs.md). Lo que cambió: Goals,
> Success Metrics, Non-Goals, Scope, `FR-32` a `FR-42`, y el registro de riesgos. El resto del
> documento describe el Modo Cuerpo y sigue vigente.
>
> **Consecuencia sobre el plan:** M4 y M5 dejan de ser prerrequisito y pasan a opcionales. El
> camino crítico del Modo Identidad es N0 → M0 → M1 → M2 → N1 → N2 → N3 → N4.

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

**Goals (ranked).** *Reordenados el 2026-09-04 — ver Revisión 0.2.0.*
1. **Sonar como un personaje concreto, en vivo, en Discord.** Clonado de voz en tiempo real con
   una latencia que permita conversar.
2. Tener también una opción por debajo de 35 ms para cuando el retardo del modo neuronal estorbe.
3. Que los controles del modo DSP sean físicamente interpretables — saber qué le estás haciendo
   al aparato fonador.
4. Adquirir base real de C++, audio en tiempo real e integración de modelos en GPU.

**Success Metrics.**

| Métrica | Baseline | Target | Timeline |
|---|---|---|---|
| **Latencia Modo Identidad, boca → cable virtual** | 140 ms algorítmicos medidos en N4; la E/S, manual | **≤ 150 ms** | fin de N4 |
| Latencia Modo Cuerpo, boca → cable virtual | por medir en M0 | ≤ 35 ms | fin de M2 |
| **Se reconoce al personaje** (juicio propio, sí/no, 5 voces) | 0 / 5 | ≥ 4 / 5 | fin de N3 |
| Bloques perdidos por incumplir plazo de inferencia | 0.08 % en 300 s simulados | < 1 % | fin de N4 |
| Uso de VRAM en la RTX 5060 (8 GB) | 1.8 GB | ≤ 4 GB | fin de N2 |
| Dropouts / xruns por hora de uso continuo | — | 0 | fin de N4 |
| Sesiones reales de uso en Discord | 0 | ≥ 3 / semana | 30 días tras N4 |
| Parámetros del Modo Cuerpo explicables sin apuntes | 0 / 6 | 6 / 6 | fin de M5 *(opcional)* |

Las dos métricas en negrita son las que deciden si el proyecto cumplió su objetivo. La última
sólo aplica si se completa el Modo Cuerpo entero, que pasó a ser opcional.

**Pendiente de verificación manual.** Lo que depende del oído o de hardware que la CI no tiene
(micrófono, altavoces, cable virtual, Discord) no lo cubre ningún test; las casillas están en el
blueprint §6:

- Oír la conversión neuronal y decidir si el retardo deja conversar (puerta N0, parte b).
- Que las costuras entre chunks no se oigan (N2).
- Reconocer al personaje en ≥ 4 de 5 voces, con modelos de personaje propios (N3).
- La latencia de ida y vuelta boca → cable virtual, en los dos modos (M0, N4).
- Una sesión real en Discord de al menos 5 minutos sin cortes (M1, N4).
- Ver la propia voz en el espectro en vivo: vocales, susurro, la misma vocal a distintos tonos (M3).
- Cómo suenan el tono y las formantes del Modo Cuerpo, el A/B del bloqueo de fase y si N = 2048 se
  queda por defecto con una voz grave (M4, M5; el punto de decisión de ADR-003).

**Non-Goals (a nivel de resultado).**
- **Entrenar modelos de voz desde cero.** Se usan modelos ya entrenados o se entrenan con
  herramientas existentes fuera de este proyecto. Aquí se construye la integración en tiempo real,
  no el pipeline de entrenamiento.
- **Hacer pasar la voz clonada por auténtica ante nadie.** Uso personal, entre gente que sabe que
  eres tú. Clonar a una persona real para engañar es fraude y tiene exposición legal.
- Ser un producto distribuible: sin instalador, sin firma de código, sin licencias, sin soporte.
- Mejorar la calidad del micrófono (cancelación de ruido, de-esser, ecualización correctiva).
- Soportar macOS o Linux.
- Procesar archivos offline. Todo es en vivo.
- Alcanzar 35 ms en el Modo Identidad. No es una limitación de ingeniería: el modelo necesita
  ventanas de contexto. Achicar el chunk baja la latencia y degrada la voz de forma proporcional.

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

**In scope — Modo Identidad (prioritario).** Conversión de voz neuronal en vivo sobre la RTX 5060 ·
carga de modelos RVC exportados a ONNX · biblioteca de voces conmutable en caliente ·
desplazamiento de tono previo a la inferencia · troceado con solape y crossfade en las costuras ·
**fallback automático a señal seca cuando la inferencia incumple su plazo** · medidores de latencia
real y de bloques perdidos.

**In scope — Modo Cuerpo.** Mono in → mono out · pitch shift ±12 semitonos · formant shift
independiente ±12 semitonos · mezcla de aliento · jitter de F0 · dry/wet · ganancia de salida ·
limitador de seguridad · espectro en vivo con envolvente y marcadores F1/F2/F3 · lectura de F0 ·
presets JSON.

**In scope — común.** Conmutador entre modos · botón de pánico · targets Standalone + VST3 ·
ruteo a cable virtual · Windows 11.

**Out of scope.** Entrenamiento de modelos · procesado estéreo real (se suma a mono) · reverb,
delay, EQ paramétrico · control por MIDI · time-stretching · cambio de género automático ·
supresión de ruido · instalador · actualizaciones automáticas · telemetría · cualquier llamada de
red.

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
- `FR-7:` La envolvente espectral se estima por liftrado cepstral pasa-bajos, con orden configurable (60 coeficientes por defecto; eran 40 hasta la medida de ADR-010).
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

**Modo Identidad — conversión neuronal** *(añadidos en la revisión 0.2.0)*
- `FR-32:` La app arranca y supervisa un proceso hijo de inferencia (`doble-infer`). Si el proceso
  muere, la app **sigue produciendo audio** en Modo Cuerpo o en seco, y lo señala en la UI.
- `FR-33:` Audio y resultados viajan por un ring buffer en **memoria compartida** con marca de
  tiempo por chunk. Nunca por red, nunca por disco.
- `FR-34:` El hilo de audio **jamás** habla con el proceso de inferencia. Empuja a un FIFO
  lock-free; un hilo trabajador del lado C++ es el único que toca la memoria compartida.
- `FR-35:` Cada chunk lleva un plazo. Si el resultado llega tarde, **se descarta** en vez de
  encolarse — encolar produce desfase acumulado, que es peor que un bloque perdido.
- `FR-36:` Cuando un chunk se pierde, la salida cae a la señal seca con crossfade, no a silencio.
- `FR-37:` Las costuras entre chunks consecutivos se unen con crossfade para que no se oigan clicks.
- `FR-38:` El tamaño de chunk es configurable y la UI muestra en vivo el compromiso: chunk menor =
  menos latencia y más artefactos.
- `FR-39:` Carga de modelos RVC en formato ONNX desde `%APPDATA%/Doble/voces`. Cambiar de voz no
  interrumpe el audio.
- `FR-40:` Al arrancar se verifica que `CUDAExecutionProvider` está **realmente activo**. Si la
  inferencia ha caído a CPU, se avisa de forma prominente en vez de funcionar lentísimo en
  silencio.
- `FR-41:` La UI muestra latencia real medida extremo a extremo, porcentaje de bloques perdidos y
  VRAM en uso.
- `FR-42:` El desplazamiento de tono previo a la inferencia se expone como parámetro: acercar tu F0
  al del modelo mejora la calidad del resultado.

**Persistencia**
- `FR-29:` Guardar y cargar presets como JSON en `%APPDATA%/Doble/presets` (era `ModuladorVoz` antes de renombrar el proyecto).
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
| **`onnxruntime-gpu` oficial no trae kernels sm_120 y cae a CPU en SILENCIO** | ~~Alta~~ **Resuelto en N0** | **Alto** | Spike **N0**: el `onnxruntime-gpu` 1.32 oficial (CUDA 13) ejecuta en sm_120, comprobado en el perfil de cada nodo. El riesgo de caer a CPU en silencio sigue existiendo ante un entorno mal montado: `FR-40` lo comprueba en cada arranque. |
| Blackwell (sm_120) rompe también PyTorch estable | Alta | Medio | Sólo afecta si hay que entrenar o exportar modelos. Se usan modelos ya exportados a ONNX. |
| Pausas del recolector de basura de Python pierden bloques | Media | Medio | El fallback de `FR-36` convierte una pausa en un bloque seco, no en un corte. Medir con `FR-41`. |
| 150 ms resultan insoportables al conversar | Media | **Alto** | Se descubre en N0, no en N4. El Modo Cuerpo queda como alternativa real a 35 ms. |
| Desfase acumulado entre los dos procesos | Media | Alto | `FR-35`: descartar lo que llega tarde en vez de encolarlo. |
| Los modelos de personajes disponibles suenan mal con mi voz | Media | Medio | `FR-42`: acercar el F0 al del modelo. Si no basta, entrenar uno propio queda fuera de alcance. |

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
