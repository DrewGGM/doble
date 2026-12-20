# Doble — Blueprint

> Documento de traspaso único.
> Modo: **Standard**. Creado 2026-09-03 · **revisado 2026-09-04 (alcance ampliado, ADR-006).**
> Fases 1 y 2 detalladas en [`01-PRD.md`](01-PRD.md) y [`02-ADRs.md`](02-ADRs.md).

---

## 1. Problema y usuarios

**Doble** — un doble de voz en tiempo real, con dos modos:

| | **Modo Identidad** *(principal)* | **Modo Cuerpo** |
|---|---|---|
| Qué cambia | Quién parece que habla | El tamaño aparente de tu aparato fonador |
| Cómo | Conversión neuronal en la RTX 5060 | DSP fuente–filtro determinista |
| Latencia | ~120–150 ms | ≤ 35 ms |
| Lo entiendes | Caja negra | Entero, línea a línea |

El objetivo es sonar como un personaje concreto en Discord, en vivo. El Modo Cuerpo existe porque
es la única vía por debajo de 35 ms y porque su infraestructura de audio la comparten los dos.

Usuario primario y único: Andrew. Sin experiencia previa en C++ ni en audio.
Hardware: RTX 5060 Laptop (8 GB, **Blackwell sm_120**), Ryzen 7 260, 31 GB de RAM.

---

## 2. Especificación

Ver [`01-PRD.md`](01-PRD.md) v0.2.0 — 42 requisitos funcionales, 8 historias de usuario, casos
borde, métricas con baseline y objetivo, y non-goals explícitos.

**Modo Identidad:** conversión neuronal en vivo · modelos RVC en ONNX · biblioteca de voces ·
troceado con crossfade · fallback a seco al incumplir plazo · medidores de latencia y bloques
perdidos.

**Modo Cuerpo:** pitch ±12 st · formantes ±12 st independientes · aliento · jitter · limitador de
seguridad · espectro con envolvente y F1/F2/F3 · presets.

**Común:** mono in/out · Standalone + VST3 · cable virtual · Windows 11 · cero red.

---

## 3. Arquitectura

### 3.1 Estilo y justificación

**Monolito por capas con núcleo funcional aislado** (hexagonal ligero).

Aplicando los criterios de decisión al caso real:

| Criterio | Situación | Consecuencia |
|---|---|---|
| Tamaño de equipo | 1 desarrollador | Monolito, sin discusión |
| Independencia de despliegue | Un binario, se ejecuta local | Irrelevante |
| Ley de Conway | Un solo autor | Sin fronteras organizativas que reflejar |
| Consistencia | Sin datos compartidos | Irrelevante |
| **Frontera crítica real** | **Hilo de UI ↔ hilo de audio** | **Esta es la única frontera arquitectónica del sistema** |

La lección importante: en este dominio, la separación que decide el éxito no es entre servicios,
sino **entre hilos**. Toda la arquitectura se organiza alrededor de esa línea (ver ADR-004).

### 3.2 Módulos y propiedad

```
src/
  dsp/                        ← núcleo funcional puro. Sólo juce_dsp, cero asignaciones, testeable solo.
    StftEngine.h/.cpp           ventaneo Hann, buffers circulares, hop, overlap-add, COLA
    SpectralEnvelope.h/.cpp     cepstrum: estimar envolvente, reescalarla y buscar F1-F3
    PhaseVocoder.h/.cpp         avance de fase, desplazamiento de picos, bloqueo de fase
    PitchDetector.h/.cpp        F0 por autocorrelación normalizada (McLeod)
    BreathNoise.h/.cpp          aliento: ruido de fase al azar en el residuo
    PitchJitter.h/.cpp          micro-variación: ruido lento sobre la razón de tono
    Xorshift.h                  ruido repetible, sin estado global
    SafetyLimiter.h/.cpp        scrub de NaN/Inf + limitador de picos  ← criticidad ALTA
  engine/
    VoiceEngine.h/.cpp          orquesta la cadena, posee todos los buffers preasignados
    BodyMode.h/.cpp             el Modo Cuerpo: fuente / filtro por trama
    SpectrumFifo.h              tramas de análisis del audio a la UI (juce::AbstractFifo)
    EngineParameters.h          POD con los valores del bloque (snapshot)
    LoadMeter.h                 carga de processBlock y xruns, para la UI (FR-28)
  neural/                     ← Modo Identidad, lado C++
    IdentityStream.h/.cpp       lado de tiempo real: anillo de entrada, ranuras, costuras
    ChunkWorker.h/.cpp          arma cada ventana, la convierte y publica el resultado
    SharedMemoryLayout.h        el contrato de la memoria compartida con doble-infer
    SharedMemoryChannel.h/.cpp  el extremo C++ de esa memoria
    InferenceBridge.h/.cpp      hilo trabajador, arranque y supervisión del proceso hijo
  plugin/
    VoiceModProcessor.h/.cpp    juce::AudioProcessor: APVTS, prepareToPlay, processBlock
    ParameterLayout.h/.cpp      definición única de parámetros  ← el "contrato de API"
    IdentityController.h/.cpp   hilo de mensajes: modo, voz, chunk, trama y latencia
    PresetLibrary.h/.cpp        presets JSON y los cinco de fábrica (FR-29, FR-30)
  ui/
    VoiceModEditor.h/.cpp       la ventana, los controles y el pánico
    IdentityPanel.h/.cpp        voces, tono previo, chunk y medidores del Modo Identidad
    SpectrumView.h/.cpp         consume el AbstractFifo que llena el hilo de audio
    PresetBar.h/.cpp            selector de presets, guardar y la descripción acústica
tests/                          Catch2 sin dispositivo de audio, más RtRules.cmake (§4.1)

doble-infer/                    ← Modo Identidad, lado Python (ADR-007)
  doble_infer/servidor.py       bucle: lee la petición, convierte, responde
  doble_infer/model.py          ContentVec + RMVPE + voz RVC en ONNX, caché de F0
  doble_infer/shm.py            el otro extremo de la memoria compartida
  doble_infer/export/           exportación de los modelos RVC a ONNX

tools/n0-spike/
  check_gpu.py                  verifica que CUDAExecutionProvider carga de VERDAD
```

**Regla de dependencia (la comprueba `RtRules.cmake`):** `dsp/` **no incluye ningún header de JUCE
salvo `juce_dsp`**. No conoce `AudioProcessor`, ni `Component`, ni `String`. Esto es lo que lo hace
testeable sin abrir una tarjeta de sonido, y lo que te permitiría portarlo a Rust o a un notebook
de Python el día que quieras.

### 3.3 El contrato de hilos

```
Hilo de UI  ──── APVTS / std::atomic<float>* ────▶  Hilo de audio
Hilo de audio ── juce::AbstractFifo (lock-free) ─▶  Hilo de UI   (espectro, F0, xruns, carga)
```

- El hilo de audio nunca lee un `juce::String`, nunca toca el `ValueTree`, nunca bloquea.
- Snapshot de parámetros al entrar en `processBlock`; el resto del bloque usa el snapshot.
- Si el FIFO de visualización está lleno, el hilo de audio **descarta**. Nunca espera.

### 3.4 Flujo de datos por bloque

```
processBlock(buffer)
 ├─ juce::ScopedNoDenormals
 ├─ snapshot = leerAtomicos()                        // EngineParameters, POD
 ├─ inputFifo.push(buffer)                           // acumula hasta completar H
 ├─ mientras inputFifo tenga H muestras:
 │    frame     = hann(inputFifo.peek(N))
 │    spectrum  = fft.forward(frame)
 │    env       = SpectralEnvelope::estimate(|spectrum|, orden)     // formantes  ← FILTRO
 │    residual  = |spectrum| / max(env, eps)                        // excitación ← FUENTE
 │    f0        = PitchDetector::estimate(frame)                    // sólo para la UI
 │    residual' = PhaseVocoder::shift(residual, fases, pitchRatio · PitchJitter)
 │    env'      = SpectralEnvelope::warp(env, formantRatio)
 │    residual" = BreathNoise(residual', breath, env')
 │    spectrum' = (env' · residual") · e^{jφ'}
 │    out       = ifft(spectrum') · hann
 │    outputFifo.overlapAdd(out, H)
 ├─ mezclar dry (retrasado N muestras) / wet
 ├─ SafetyLimiter::process()                         // NaN scrub + techo −1 dBFS
 └─ uiFifo.tryPush(espectro, f0, µs)                 // no bloqueante
```

Las dos líneas marcadas FUENTE y FILTRO son el Modo Cuerpo entero.

### 3.4b Flujo del Modo Identidad

La regla que lo gobierna todo: **el hilo de audio nunca espera a la GPU.**

```
Hilo de audio (tiempo real, nunca bloquea)
  │
  ├─ inFifo.push(bloque)  ──────────▶  Hilo trabajador (NO tiempo real)
  │                                      ├─ arma chunk + contexto previo
  │                                      ├─ escribe en memoria compartida
  │                                      │        ↕  doble-infer (Python)
  │                                      │           F0 + inferencia ONNX
  │                                      │           en la RTX 5060
  │                                      └─ outFifo.push(resultado + marca)
  │
  └─ ¿hay resultado dentro de plazo?
       sí  → crossfade con el chunk anterior y sale        (FR-37)
       no  → sale la señal SECA con crossfade, cuenta      (FR-35, FR-36)
             el bloque perdido y sigue. Nunca silencio.
```

**Por qué se descarta lo que llega tarde en vez de encolarlo:** encolar convierte un retraso
puntual en desfase permanente. Cada bloque tardío que guardas empuja todos los siguientes, y al
cabo de un minuto hablas con medio segundo de retraso acumulado que ya no se recupera. Perder un
bloque se oye una vez; encolarlo se oye para siempre.

### 3.5 Datos

No hay base de datos, ni caché, ni ORM, ni migraciones. Estado del plugin en XML vía APVTS;
presets como archivos JSON en `%APPDATA%`. Declarado explícitamente para cerrar la puerta a
inventar persistencia que nadie pidió.

### 3.6 Contratos

En ausencia de una API de red, los dos contratos reales son:

1. **`ParameterLayout.h`** — es el contrato con el host VST y con los presets guardados.
   *Regla de versionado: nunca renombrar un `parameterID`; sólo añadir, con valor por defecto.*
   Un preset viejo debe seguir cargando cuando aparezcan parámetros nuevos.
2. **La interfaz de `VoiceEngine`** — la frontera entre el núcleo DSP y JUCE. Tres métodos, nada
   más: `prepare(sampleRate, maxBlockSize)`, `process(float*, int, const EngineParameters&)`,
   `reset()`.

### 3.7 ADRs

| ID | Decisión |
|---|---|
| [ADR-001](02-ADRs.md#adr-001-c-con-juce-8-como-framework) | C++ con JUCE 8, plantilla Pamplejuce |
| [ADR-002](02-ADRs.md#adr-002-phase-vocoder-stft--envolvente-cepstral-como-motor) | Phase vocoder STFT + envolvente cepstral |
| [ADR-003](02-ADRs.md#adr-003-n--1024--h--256-como-punto-de-latencia-por-defecto) | N = 1024 / H = 256 por defecto, 2048 conmutable |
| [ADR-004](02-ADRs.md#adr-004-apvts--atómicos-como-única-frontera-ui--audio) | APVTS + atómicos como única frontera UI ↔ audio |
| [ADR-005](02-ADRs.md#adr-005-app-standalone--cable-virtual-como-ruta-de-entrega) | Standalone + cable virtual (VoiceMeeter) |
| [ADR-006](02-ADRs.md) | **Dos modos: Cuerpo (DSP) e Identidad (neuronal)** |
| [ADR-007](02-ADRs.md) | **Inferencia en proceso Python aparte, no dentro del plugin** |
| [ADR-008](02-ADRs.md) | Baseline de calidad aplicable con MSVC y JUCE |
| [ADR-009](02-ADRs.md) | Troceado, plazos y puente del Modo Identidad |
| [ADR-010](02-ADRs.md) | El Modo Cuerpo: envolvente, F0, tono y laboratorio |
| [ADR-011](02-ADRs.md) | El carácter: aliento y micro-variación |
| [ADR-012](02-ADRs.md) | Presets y medidor de carga |

### 3.8 Lo que deliberadamente NO se construye todavía

- **Entrenar modelos.** Se usan modelos ya exportados a ONNX; el pipeline de entrenamiento queda
  fuera. *(Cambiado el 2026-09-04: la conversión neuronal en sí pasó a estar dentro del alcance.)*
- Supresión de ruido (RNNoise, RTX Voice).
- Procesado estéreo real, MIDI, time-stretch, armonizador.
- Driver de audio virtual propio.
- Instalador, firma de código, actualizaciones, telemetría, nube de presets.
- macOS, Linux, AU, AAX, CLAP.
- Cualquier capa de abstracción "por si acaso" sobre JUCE.

---

## 4. Baseline de ingeniería

En este dominio, el equivalente al checklist de seguridad no es OWASP. Son tres cosas:
**seguridad de tiempo real**, **seguridad auditiva** y **privacidad del micrófono**.

### 4.1 Reglas duras del hilo de audio

Todo lo que sigue se verifica en cada revisión. Una casilla marcada tiene además una prueba
automática que la respalda, citada al lado. `RtRules.cmake` es una comprobación léxica (un test de
CTest): busca nombres prohibidos en el código, sin comentarios, de `src/dsp/`, `src/engine/`,
`IdentityStream` y el tramo de `processBlock` de `VoiceModProcessor.cpp`.

- [x] Cero `new` / `delete` / `malloc` en `processBlock` — incluye `std::vector::push_back` y
      `resize`, `std::string`, y `std::function` con captura grande. *`new` (también el alineado):
      la trampa de asignaciones sobre `processBlock` (también al soltar el pánico), `VoiceEngine`,
      `StftEngine`, `IdentityStream` y cada etapa del Modo Cuerpo. `malloc`, `calloc` y
      `realloc`: `RtRules.cmake`.*
- [x] Cero mutex, locks o variables de condición. *`RtRules.cmake`. Excepción documentada en
      ADR-008: el `SpinLock` nunca disputado del FFT de JUCE.*
- [x] Cero E/S de archivo. Cero `DBG()` y cero logging. *`RtRules.cmake`.*
- [x] Cero excepciones; `noexcept` donde corresponda. *`RtRules.cmake` prohíbe `throw`; el test
      "El camino de tiempo real es noexcept" lo comprueba al compilar.*
- [x] Cero llamadas a la UI o al sistema operativo. *`RtRules.cmake`: ni `windows.h`, ni los
      módulos de UI de JUCE, ni `juce::String`, `juce::File`, `juce::ValueTree`,
      `MessageManager`, `getActiveEditor`, `repaint`, `triggerAsyncUpdate`, `sendChangeMessage`,
      `Thread::sleep`, `sleep_for` o `Sleep`. Excepción documentada en ADR-012: `processBlock` lee
      `steady_clock::now()` (QueryPerformanceCounter, sin bloqueo) para el medidor de carga.*
- [ ] Todo bucle acotado por constantes fijadas en `prepare`. *`RtRules.cmake` prohíbe los bucles
      sin condición o sin salida a la vista (`for (;;)`, `while (true)`, `do … while`, `goto`).
      Que la condición de cada `for` y cada `while` dependa sólo de constantes de `prepare` o del
      tamaño del bloque no lo puede ver una comprobación léxica, y ningún test la mide sin
      depender del reloj de la máquina: la casilla sigue respaldada sólo por la revisión (la del
      2026-12-20 no encontró bucles sin cota).*
- [x] `juce::ScopedNoDenormals` al entrar en `processBlock`. *Test "processBlock trabaja sin
      numeros subnormales".*
- [x] Todos los buffers reservados en `prepareToPlay(sampleRate, maxBlockSize)`. *La trampa de
      asignaciones.*
- [x] Parámetros vía `std::atomic<float>*` cacheados en el constructor. *`RtRules.cmake` prohíbe
      `getRawParameterValue` y `getParameter` en el tramo de `processBlock`.*
- [x] Comunicación audio → UI únicamente por `juce::AbstractFifo`. *Enmienda de ADR-004: los
      indicadores escalares viajan por `std::atomic`. Test "VoiceEngine publica espectro,
      envolvente y F0 para la UI"; `RtRules.cmake` prohíbe en el hilo de audio las llamadas a la UI
      de la casilla anterior.*

### 4.2 Seguridad auditiva — no negociable

Un bug de DSP no devuelve un 500: mete ruido a fondo de escala en tus audífonos. Esto es real y
puede dañar el oído.

- Limitador de picos con techo en −1 dBFS como **última** etapa, **no desactivable**. *Tests de
  `SafetyLimiter` y "VoiceEngine limita la salida despues del volumen" (+12 dB, los dos modos).*
- Scrub de NaN/Inf: si `!std::isfinite(x)` en cualquier muestra, se silencia el bloque completo y
  se enciende una bandera de fallo visible. *Tests de `SafetyLimiter`. Además, lo no finito que
  entra del host se deja en cero y lo que devuelve `doble-infer` sin ser voz cae a seco.*
- Botón y atajo de **pánico** que silencian al instante. *Tests "VoiceEngine silencia la salida
  cuando se activa el panico" y "Esc activa y suelta el panico".*
- Rampa de entrada de 50 ms al arrancar el audio y tras cualquier cambio de dispositivo. *Tests
  "SafetyLimiter dura 50 ms de rampa a cualquier tasa" y "reset y prepareToPlay rearman la rampa
  de entrada".*
- En el README, en negrita: **prueba siempre a volumen bajo antes de ponerte los audífonos.**

### 4.3 Privacidad

Captura de micrófono. Reglas: nada se escribe a disco salvo que pulses "grabar" explícitamente ·
cero conexiones de red · cero telemetría · el binario no debe abrir ningún socket, y eso es
verificable. Trivial porque es sólo para ti — pero se declara.

### 4.4 Calidad de código

| Regla | Valor |
|---|---|
| Warnings | `-Wall -Wextra`, warnings como errores en CI |
| Formato | clang-format (estilo JUCE), verificado en CI |
| Análisis estático | clang-tidy: `cppcoreguidelines-*`, `performance-*` |
| Longitud de función | ≤ 50 líneas |
| Longitud de archivo | ≤ 400 líneas |
| Memoria | Nada de `new` crudo: `std::unique_ptr`, `juce::HeapBlock`, `std::array` |
| Constantes | Sin números mágicos: `kDefaultFftSize`, `kCepstralOrder`, `kLimiterCeilingDb` |
| Headers | Prohibido `using namespace juce;` en cualquier `.h` |
| Sanitizers | AddressSanitizer y UBSan activos en la build de Debug |

### 4.5 Observabilidad, adaptada al dominio

No hay Prometheus ni trazas distribuidas. El equivalente honesto:

- **SLI:** tiempo de `processBlock` en µs frente a su presupuesto (`blockSize / sampleRate`).
- **SLO:** `processBlock` por debajo del 70 % del presupuesto en el percentil 99.
- **Error budget:** si supera el 70 % se marca en ámbar en la UI; por encima del 100 % es un xrun,
  y se cuenta. Objetivo: cero xruns por hora (`FR-28`). La UI muestra el bloque más caro de cada
  décima de segundo (`LoadMeter`); el p99 lo mide el test oculto `[perf]` (ADR-012).
- **Logging:** no hay registro a disco (§4.3: nada se escribe sin pulsar "grabar"). Los eventos
  del audio —fallo del limitador, entrada saturada, xruns, chunks perdidos— llegan a la UI como
  indicadores atómicos y se ven en la ventana (ADR-004, enmienda; ADR-012).

### 4.6 CI/CD

GitHub Actions, heredado de Pamplejuce:

```
commit → build (MSVC, Release + Debug con sanitizers)
       → clang-format --check
       → clang-tidy
       → tests Catch2 (incluye el test de RT-safety)
       → pluginval --strictness-level 10 sobre el VST3
       → artefacto .zip (exe standalone + .vst3)
```

No hay "deploy a producción". Un release es un zip etiquetado.

### 4.7 Documentación obligatoria

| Documento | Cuándo se actualiza |
|---|---|
| `README.md` con la **guía de ruteo de Windows paso a paso** | cada cambio en la cadena de audio |
| `docs/adr/` | cada decisión de diseño |
| **`docs/dsp-notes.md`** — el cuaderno de acústica | **cada milestone; es el entregable del objetivo 2** |
| `CHANGELOG.md` | cada milestone |

---

## 5. Estrategia de pruebas

### 5.1 Puertas TG por componente

| Componente | Criticidad | TG1 unit | TG2 integ | TG3 E2E | TG4 contract | TG5 smoke | TG6 property |
|---|---|:--:|:--:|:--:|:--:|:--:|:--:|
| `dsp/StftEngine` | MEDIA-ALTA | ✅ | ❌ | ❌ | ❌ | ❌ | ✅ |
| `dsp/SpectralEnvelope` | MEDIA-ALTA | ✅ | ❌ | ❌ | ❌ | ❌ | ✅ |
| `dsp/PhaseVocoder` | MEDIA-ALTA | ✅ | ❌ | ❌ | ❌ | ❌ | ✅ |
| `dsp/PitchDetector` | MEDIA | ✅ | ❌ | ❌ | ❌ | ❌ | ✅ |
| `dsp/SafetyLimiter` | **ALTA** | ✅ | ❌ | ❌ | ❌ | ❌ | ✅ |
| `engine/VoiceEngine` | MEDIA-ALTA | ✅ | ✅ | ❌ | ❌ | ❌ | ✅ |
| `plugin/VoiceModProcessor` | MEDIA | ⚠️ | ✅ | ❌ | ✅ | ✅ | ❌ |
| `ui/*` | BAJA | ❌ | ❌ | ❌ | ❌ | ❌ | ❌ |

**Cobertura:** núcleo `dsp/` ≥ 85 % de ramas · `SafetyLimiter` ≥ 95 % · `ui/` sin objetivo.
La mide el job `coverage` de la CI (clang-cl con la instrumentación de LLVM sobre `mv_tests`,
`tools/cobertura_dsp.py`), que falla por debajo de cualquiera de los dos umbrales. Medido el
2026-12-20: **`dsp/` 94.4 % de ramas (151 de 160)**, `SafetyLimiter` 100 % (12 de 12). Las nueve que
faltan están en `BreathNoise` (2), `PhaseVocoder` (2), `PitchDetector` (3) y `Xorshift.h` (2); el
job imprime la cifra de cada archivo.
**TDD obligatorio** en `dsp/` y `engine/`. Sin TDD en `ui/` ni en el cableado de JUCE.

### 5.2 Los seis tests que valen más que todos los demás

1. **Reconstrucción perfecta.** Ruido rosa → STFT → ISTFT sin procesar → error RMS < −60 dBFS.
   *Si esto falla, nada más importa.* Es el primer test que se escribe en M2.
2. **Identidad.** Motor con todos los parámetros neutros → salida ≈ entrada. Es el tripwire que
   atrapa la mayoría de las regresiones futuras, gratis.
3. **Tono verificable.** Seno de 220 Hz con shift de +12 st → el detector mide 440 ± 2 Hz.
4. **Formantes independientes.** Señal con formante sintético en 800 Hz, `formantShift` +12 st y
   `pitchShift` 0 → el pico de la envolvente aparece en 1600 ± 50 Hz **y F0 no cambia**.
   *Este test es la tesis del proyecto escrita como aserción ejecutable.*
5. **RT-safety.** `operator new` global instrumentado durante `processBlock` → cero llamadas.
6. **Robustez de bloque.** El mismo audio procesado en bloques de 64, 127, 512 y 1024 produce
   salidas idénticas dentro de 1e−5.

### 5.3 Omisiones deliberadas

Sin E2E de UI (proyecto personal, coste desproporcionado) · sin contract tests entre módulos
internos (un solo consumidor) · sin tests de integración para funciones puras · sin tests para
código de exploración del cuaderno.

---

## 6. Plan de ejecución

> **Revisado el 2026-09-04.** El Modo Identidad pasa a ser el objetivo principal (ADR-006). El
> camino crítico es **N0 → M0 → M1 → M2 → N1 → N2 → N3 → N4**. Los hitos M3, M4 y M5 completan el
> Modo Cuerpo y ahora son **opcionales**: se pueden hacer en paralelo, después, o nunca.

Cada hito termina en **algo audible el mismo día**. Es la única defensa real contra el abandono de
un proyecto personal.

### N0 — Spike neuronal · 2–3 horas · **antes que nada**

No es un milestone, es una comprobación. Existe porque tu RTX 5060 es Blackwell (sm_120) y el
`onnxruntime-gpu` oficial **no trae kernels para esa arquitectura**: cae a CPU sin dar error.

| Tarea | Salida |
|---|---|
| N0.1 | Instalar una build de `onnxruntime-gpu` con kernels sm_120 (las de la comunidad; la oficial de PyPI no sirve). |
| N0.2 | Ejecutar `tools/n0-spike/check_gpu.py`. Verificar que `CUDAExecutionProvider` **aparece y se usa de verdad**, no que esté sólo listado. |
| N0.3 | Instalar `w-okada/voice-changer`, cargar un modelo cualquiera y **oírlo**. Medir la latencia percibida y anotar si es tolerable al conversar. |

> **Puerta N0.** Dos condiciones: (a) CUDA carga de verdad y una inferencia tarda menos de ~80 ms;
> (b) al oírlo, el retardo te parece tolerable para conversar. Si falla (a), el Modo Identidad no
> existe en esta máquina. Si falla (b), el proyecto vuelve a ser el Modo Cuerpo y te ahorras dos
> meses.

**Resultado (2026-12-20).** Datos completos en [`dsp-notes.md`](dsp-notes.md#n0--el-spike-neuronal).

- [x] N0.1 — No hizo falta una build de la comunidad: el `onnxruntime-gpu` 1.32.0 oficial (CUDA 13)
      con los extras `[cuda,cudnn]` trae kernels para sm_120.
- [x] N0.2 — `check_gpu.py` lee en el perfil de ONNX Runtime qué proveedor ejecutó cada nodo:
      `CUDAExecutionProvider`, 3.8–4.4× más rápido que la CPU en el mismo grafo.
- [ ] N0.3 — **Pendiente de verificación manual**: oír la conversión y juzgar el retardo. Sustituto
      objetivo: un render offline con el modelo base (sin NaN, energía correlada 0.78 con la
      entrada, 91 % de tramas a menos de 50 cents del F0 esperado).
- [x] Puerta (a), en el límite: la cadena RVC completa (ContentVec + RMVPE + sintetizador) corre
      entera en CUDA con mediana de 53–60 ms y p99 de 63–90 ms con 1 s de contexto. Con la GPU
      compartida con otros procesos llegó a 230–340 ms.
- [ ] Puerta (b) — **pendiente de verificación manual** (oído).

### M0 — Viabilidad de audio · 1 semana

Entorno de compilación, ruteo de Windows montado, y **medición de la latencia round-trip real** con
passthrough puro. Detalle en [`routing-windows.md`](routing-windows.md).

> **Puerta M0.** Sin ≤ 35 ms de passthrough puro, ningún modo llega a su presupuesto. Rediseñar,
> no seguir programando.

**Estado (2026-12-20).**

- [x] Entorno de compilación: MSVC (Build Tools 2022 en local, VS 18 en la CI) compila VST3,
      standalone y las dos suites.
- [ ] Ruteo de Windows montado — **pendiente de verificación manual**: en esta máquina no hay
      VoiceMeeter ni VB-CABLE, y instalarlos es un driver que no se instala sin ti.
- [ ] Latencia round-trip real — **pendiente de verificación manual** (hace falta el micrófono,
      los altavoces y el cable). Sustituto objetivo: la latencia algorítmica del Modo Cuerpo es
      exactamente N = 1024 muestras, verificada por test; `routing-windows.md` explica cómo
      restarla de la medida.

### M1 — Andamiaje · 1 semana

Proyecto compilando, APVTS, UI mínima, CI verde, test de RT-safety funcionando.
**Sale:** tu voz llega a Discord con control de volumen.

**Estado (2026-12-20).**

- [x] Compila, APVTS, UI mínima con pánico (botón y Esc).
- [x] CI verde: formato (clang-format), clang-tidy, warnings como errores, AddressSanitizer en
      Debug, tests y pluginval al nivel 10 (ADR-008).
- [x] RT-safety: la trampa de asignaciones audita `processBlock` entero.
- [x] Volumen con rampa de 20 ms (FR-18), verificado por test.
- [ ] Tu voz llega a Discord — **pendiente de verificación manual** (cable virtual y micrófono).

### M2 — Troceado, solape y seguridad · 1–2 semanas · **compartido por ambos modos**

Aquí está el trabajo que sirve a los dos modos, y por eso no se salta:

| Tarea | Para qué sirve |
|---|---|
| T2.1 · Buffers circulares, acumulación por hop, overlap-add | Modo Cuerpo **y** troceado del Modo Identidad |
| T2.2 · Test 1 (reconstrucción perfecta) hasta verde | Demuestra que las costuras no suenan |
| T2.3 · Test 6 (bloques arbitrarios) | Los hosts entregan tamaños irregulares |
| T2.4 · `SafetyLimiter` con TDD | Protege tu oído en los dos modos |

**Sale:** passthrough que va y vuelve por ventanas sin que se note. El problema de coser trozos de
audio sin artefactos, resuelto a mano — que es exactamente el problema de las costuras del modelo
neuronal.

**Estado (2026-12-20).**

- [x] T2.1 · Overlap-add con Hann periódica y H = N/4; latencia exacta de N muestras.
- [x] T2.2 · Test 1: error de reconstrucción < −60 dBFS con N = 1024 y N = 2048.
- [x] T2.3 · Test 6: bloques de 1 a 4096 y una secuencia aleatoria dan la misma salida (< 1e−5).
- [x] T2.4 · `SafetyLimiter` con TDD: NaN/Inf silencian el bloque, techo garantizado en −1 dBFS,
      rampa de 50 ms que viaja con la señal, bandera de fallo visible en la UI.
- [x] pluginval `--strictness-level 10` en verde.
- [ ] "Sin que se note" al oído — **pendiente de verificación manual**; lo objetivo lo cubren los
      tests 1 y 6.

### N1 — El puente · 1–2 semanas

| Tarea | Salida |
|---|---|
| N1.1 | Proceso `doble-infer` en Python: carga un modelo ONNX y expone una función de conversión. |
| N1.2 | Ring buffer en memoria compartida entre C++ y Python, con marca de tiempo por chunk (`FR-33`). |
| N1.3 | Hilo trabajador en C++ que habla con la memoria compartida. **El hilo de audio nunca lo hace** (`FR-34`). |
| N1.4 | Arranque y supervisión del proceso hijo; si muere, el audio sigue (`FR-32`). |

**Sale:** tu voz sale convertida. Con clicks y con retardo, pero convertida.

**Estado (2026-12-20).**

- [x] N1.1 · `doble-infer serve`: ContentVec + RMVPE + voz RVC v2 en ONNX sobre CUDA.
- [x] N1.2 · Región de memoria compartida con dos eventos con nombre; cada petición lleva su
      número de secuencia y su posición absoluta (FR-33). Contrato en `SharedMemoryLayout.h` y
      `shm.py`, probado por los dos lados.
- [x] N1.3 · `InferenceBridge` + `ChunkWorker`: el único que toca la memoria compartida; el hilo
      de audio sólo copia a un anillo y lee ranuras (FR-34).
- [x] N1.4 · Proceso hijo vigilado por latido, reiniciado con espera creciente, cerrado si el
      plugin muere; si no está, el audio sigue en seco (FR-32).
- [x] Sale convertida: la sesión en vivo `mv_tests "[live]"` pasa audio por el modelo real en la
      GPU. Que suene a voz convertida es **pendiente de verificación manual** (oído).

### N2 — Coser las costuras · 1 semana

| Tarea | Salida |
|---|---|
| N2.1 | Crossfade entre chunks consecutivos (`FR-37`). Es lo que quita los clicks. |
| N2.2 | Gestión de contexto: cuánto audio previo necesita el modelo para no cortar palabras. |
| N2.3 | Plazo por chunk y descarte de lo que llega tarde (`FR-35`). Encolar produce desfase acumulado. |
| N2.4 | Fallback a seco con crossfade cuando se pierde un bloque (`FR-36`). |

**Sale:** suena limpio. **Este es el hito que decide si el proyecto es usable.**

**Estado (2026-12-20).** Diseño en ADR-009.

- [x] N2.1 · Costura de medio Hann entre chunks: con un modelo identidad la salida es la entrada
      retrasada, sin rastro de las costuras (error < 1e−6).
- [x] N2.2 · Contexto a la izquierda (1 s por defecto) en cada ventana.
- [x] N2.3 · Plazo por chunk; lo tardío se descarta y, tras un atasco, se salta a lo actual sin
      acumular desfase (test).
- [x] N2.4 · Caída a seco con fundido: sin saltos de más de 2e−3 entre muestras (test).
- [ ] "Suena limpio" — **pendiente de verificación manual** (oído).

### N3 — Voces y control · 1 semana

Biblioteca de modelos conmutable en caliente (`FR-39`) · desplazamiento de tono previo a la
inferencia (`FR-42`) · verificación de CUDA al arrancar con aviso visible (`FR-40`) · conmutador
entre Modo Cuerpo y Modo Identidad.

**Sale:** eliges personaje de una lista y hablas. **Aquí el proyecto cumple su objetivo.**

**Estado (2026-12-20).**

- [x] Biblioteca en `%APPDATA%/Doble/voces`, cambio en caliente sin cortar el audio (FR-39).
- [x] Tono previo a la inferencia, ±24 st (FR-42).
- [x] Verificación de CUDA en el perfil de cada sesión y aviso rojo en la UI si cae a CPU (FR-40).
- [x] Conmutador Cuerpo / Identidad con fundido de 50 ms y latencia declarada según el modo.
- [ ] "Se reconoce al personaje, ≥ 4/5" — **pendiente de verificación manual**: exige oído y tus
      modelos de personaje (la voz base no es ninguno).

### N4 — Latencia y afinado · 1 semana

Barrido de tamaño de chunk contra calidad (`FR-38`) · optimizaciones de ONNX (fp16, IO binding,
grafo optimizado) · medidores de latencia real, bloques perdidos y VRAM (`FR-41`) · sesión larga de
uso real cazando dropouts.

**Sale:** la cifra de latencia final y la decisión de dónde te quedas en el compromiso.

**Estado (2026-12-20).** Medidas en [`dsp-notes.md`](dsp-notes.md#n4--latencia-y-afinado).

- [x] Barrido de chunk de 40 a 100 ms en vivo contra la GPU real (FR-38).
- [x] Grafos CUDA + IO binding + caché de F0: inferencia de 75 a 21 ms de mediana (p99 26 ms).
- [x] Medidores de latencia, inferencia (la que mide `doble-infer` y la ida y vuelta, por separado),
      perdidos y VRAM en la UI (FR-41).
- [x] Sesión simulada de 300 s a tiempo real: 0.08 % de chunks perdidos (sólo el arranque).
- [x] Cifra: **140 ms algorítmicos** por defecto (chunk 80 + costura 20 + plazo 40).
- [ ] Latencia boca → cable y sesión real de uso — **pendiente de verificación manual**
      (micrófono, cable virtual y oído).

### M3 – M5 — Modo Cuerpo completo · **opcional, en paralelo**

`SpectralEnvelope` y el espectro en vivo (M3) · `PhaseVocoder` y desplazamiento de tono (M4) ·
formantes independientes (M5). Ya no bloquean nada. Dos razones para hacerlos igualmente: son la
única vía por debajo de 35 ms, y `PitchDetector` de M3 **también le sirve al Modo Identidad**.

**Estado M3 (2026-12-20).** Diseño en ADR-010.

- [x] `SpectralEnvelope` por liftrado cepstral, orden configurable de 10 a 100, 60 por defecto
      (FR-7). Tests: el pico cae a menos de un bin del formante (F0 de 100 a 250 Hz, formantes de
      500 a 2500 Hz), el peine de armónicos no pasa a la envolvente, escala con la ganancia y el
      silencio da el suelo sin NaN.
- [x] `PitchDetector` por McLeod (FR-12): un seno de 65 a 490 Hz a menos del 0.5 %, sin
      confundir F0 con un armónico cuando hay formante, 0 en ruido y en silencio y el mismo
      resultado con cualquier tamaño de bloque.
- [x] Espectro en vivo con la envolvente, F1–F3 y el F0 detectado y el resultante (FR-24 a
      FR-26), por `SpectrumFifo` (test "VoiceEngine publica espectro, envolvente y F0 para la UI").
- [ ] Ver tu voz en pantalla (los experimentos del cuaderno: vocales, susurro, la misma vocal a
      distintos tonos) — **pendiente de verificación manual** (micrófono).

**Estado M4 (2026-12-20).**

- [x] `PhaseVocoder` sobre el residuo, con avance de fase corregido y bloqueo de fase por picos
      (FR-9): cada pico se traslada con su región a su frecuencia nueva (ADR-010). Parámetro
      `phaseLocking` para el A/B. Tests: con razón 1 los bins salen intactos; un seno desplazado
      de ×0.5 a ×2 mide su frecuencia nueva a menos del 0.5 % en cada trama (con bloqueo) y sale
      puro, con más del 98 % de su energía a ±30 Hz de ella; al volver a razón 1 no hay hueco de
      más de 1 dB y la salida vuelve a ser la entrada; el silencio sigue en silencio.
- [x] Test 3 del blueprint: un seno de 220 Hz con +12 st mide 440 ± 2 Hz a la salida del motor.
- [x] El tono mueve la fuente y deja las formantes (FR-9, FR-13): con F0 de 120 a 200 Hz y el
      tono ×0.75 o ×1.5, los armónicos nuevos se apartan de la envolvente original con una
      desviación típica de menos de 5 dB, y de la envolvente desplazada con el tono, con más del
      doble.
- [ ] Cómo suena: la phasiness, el A/B del bloqueo y las oclusivas — **pendiente de
      verificación manual** (oído).

**Estado M5 (2026-12-20).**

- [x] Formantes independientes (FR-10, FR-14): la envolvente se reescala por su lado y el residuo
      desplazado se multiplica por ella. Test 4 del blueprint: una voz de 150 Hz con formante en
      800 Hz y +12 st de formantes da el pico de la envolvente en 1600 ± 50 Hz y el mismo F0, con
      N = 1024 y con N = 2048.
- [x] Tono y formantes a la vez, cada uno por su lado: con el tono ×0.75 y las formantes ×1.5,
      los armónicos nuevos se apartan de la envolvente desplazada con una desviación típica de
      menos de 5 dB, y de la original con más del doble.
- [x] Conmutador de trama N = 1024 / 2048 (ADR-003, FR-5): se cambia con el audio en marcha
      desde el hilo de mensajes y el host recibe la latencia nueva (test). Con N = 2048 y todo
      neutro el motor sigue devolviendo la entrada, 2048 muestras después.
- [x] Coste medido en esta máquina, compartida con otros procesos (test oculto `[perf]`, Modo
      Cuerpo con tono y formantes más el anillo del Modo Identidad, sin inferencia): p99 de 571 a
      667 µs por bloque de 512 a 48 kHz con N = 1024 y de 578 a 922 µs con N = 2048, del 5 al
      9 % del presupuesto de 10.7 ms.
- [ ] Qué combinación suena más creíble, y si N = 2048 se queda por defecto con tu voz grave (el
      punto de decisión de ADR-003) — **pendiente de verificación manual** (oído). Dato para
      decidir: con N = 2048 los armónicos de una voz grave se resuelven mejor, pero lo que la
      envolvente no alcanza de un formante agudo se queda en el residuo y no se mueve; con
      F0 = 120 Hz el pico del test 4 cae en 1125 Hz en vez de 1600 (test oculto `[medida]`).

### M6 — Carácter, presets y medidores · 1 semana

Aliento (FR-15) y micro-variación (FR-16), presets JSON (FR-29, FR-30) y los medidores de carga
y xruns (FR-28). Diseño del carácter en ADR-011.

**Estado (2026-12-20).**

- [x] Aliento: ruido en el residuo, conformado por la envolvente desplazada, con mezcla de igual
      potencia. Tests: con 0 el residuo sale intacto; la energía que va a sonar se conserva; al
      100 % el detector no encuentra F0 en más del 90 % de las tramas y la salida conserva el nivel
      (a menos de 1.5 dB) y el reparto entre graves y agudos (a menos de 6 dB); con poco aliento
      el F0 se sigue midiendo, y cada vez en menos tramas según sube.
- [x] Micro-variación: ruido de valores a 8 Hz con media onda de coseno sobre la razón de tono.
      Tests: en 0 la razón es 1 exacta; nunca pasa de ±2 % por la profundidad y llega a usarla; no
      salta entre tramas; el 90 % de su energía está por debajo de 4 Hz; un seno de 220 Hz se pasea
      dentro de ±2 % (más la precisión del detector) y en 0 se queda quieto.
- [x] Test 6 con los dos encendidos: bloques de 64, 127, 512 y 1024 dan la misma salida (< 1e−5).
- [x] Coste con el Modo Cuerpo entero (tono, formantes, aliento al 50 % y micro-variación al 100 %;
      test oculto `[perf]`, máquina compartida con otros procesos): p99 de 886 a 1426 µs por bloque
      de 512 a 48 kHz con N = 1024 y de 819 a 1381 µs con N = 2048, del 8 al 13 % del presupuesto.
- [x] Los diales vuelven a estar activos, y un estado guardado antes de M6 carga con su aliento y su
      micro-variación y suena distinto que sin ellos (test); uno del layout 1 carga con lo nuevo por
      defecto.
- [x] Presets JSON en `%APPDATA%/Doble/presets` y cinco de fábrica con su descripción acústica
      (FR-29, FR-30): selector, guardar y la descripción del elegido en la ventana. Tests: los de
      fábrica son cinco, del Modo Cuerpo y se describen; un preset pone sus valores y lo que no
      trae en su valor por defecto sin tocar el chunk, la trama, el tono previo ni el volumen; va
      a JSON y vuelve igual a otra instancia sin el pánico; uno
      roto, de otra versión o con valores raros no rompe nada. Guardar con el diálogo de archivos
      se probó una vez a mano en la ventana (el JSON salió con los doce parámetros).
- [x] Medidor de carga (FR-28): el bloque más caro de cada décima de segundo, en % del presupuesto
      y en µs, ámbar por encima del 70 %, y la cuenta de xruns. Tests del medidor y de que
      `processBlock` lo alimenta.
- [ ] Cuánto aliento y cuánta micro-variación suenan naturales — **pendiente de verificación
      manual** (oído; las preguntas están en `dsp-notes.md`, M6).

### M7 — Cuaderno y cierre · 3 días

`dsp-notes.md`, README con la guía de ruteo, ADRs cerrados.

**Estado (2026-12-20).**

- [x] README con el estado real de cada hito, la guía de ruteo enlazada
      ([`routing-windows.md`](routing-windows.md)) y todo lo pendiente de verificación manual.
- [x] ADR-001 a ADR-012 al día con lo que hace el código. ADR-003 sigue abierta a propósito: la
      decisión entre N = 1024 y 2048 es de oído (§8).
- [x] `dsp-notes.md` con lo que miden los tests en cada hito, para contrastarlo con lo que se oiga.
- [ ] Lo que el cuaderno pide escribir con tus palabras —las observaciones de cada experimento, las
      vocales, los seis parámetros explicados sin apuntes y la medida de M0— **pendiente de
      verificación manual**: es tu escucha y tu micrófono, no se puede rellenar por ti.

---

## 7. Definition of Done

Por tarea, no por milestone:

- [ ] Implementado según los `FR-n` que referencia
- [ ] Tests unitarios en verde; el componente alcanza su objetivo de cobertura
- [ ] **El test de identidad y el de RT-safety siguen en verde**
- [ ] `pluginval --strictness-level 10` pasa
- [ ] Sin warnings nuevos; clang-format y clang-tidy limpios
- [ ] Probado con voz real durante ≥ 5 minutos sin xruns
- [ ] Los parámetros nuevos se guardan y se cargan correctamente
- [ ] **Anotado en `dsp-notes.md` qué hace acústicamente** ← esto cierra el objetivo de aprendizaje
- [ ] `CHANGELOG.md` actualizado

La penúltima casilla es la que impide que el proyecto se convierta en "una herramienta que
funciona pero no sé por qué".

---

## 8. Preguntas abiertas y riesgos vivos

| Pregunta | Impacto |
|---|---|
| ¿También como filtro VST en OBS, o sólo standalone? | Cambia la prioridad del target VST3 |
| ¿Interfaz de audio o micro integrado? | Determina si ASIO es viable en M0 |
| ¿Horas por semana disponibles? | Recalibra los 8–10 semanas del plan |
| ¿Repo público o privado? | Afecta licencia (ADR-001) y nivel de documentación |
| ¿Hace falta fp16? **Decidido: no por defecto.** Ahorraría ~4 ms por chunk, pero ContentVec deriva un 1.5 % y su efecto en la voz nadie lo ha oído. Queda como mejora futura (no está implementado como opción): convertir RMVPE cuesta 2.9 s al cargar y una copia de 172 MB en disco | Margen de plazo en GPUs más lentas o cargadas (N4) |
| ¿Hace falta SOLA en las costuras? No se implementa hasta la escucha manual (ADR-009, alternativa 2) | Calidad de las costuras (N2) |
| ¿N = 1024 o 2048 por defecto en el Modo Cuerpo? Se decide oyendo tu voz grave con el conmutador; datos en ADR-010 y dsp-notes (M5) | Cierra ADR-003 |
| ¿Envolvente verdadera para el residuo? Sólo si la escucha encuentra formantes que no se mueven del todo con N = 2048 (ADR-010, alternativa 3) | Calidad del Modo Cuerpo con N = 2048 |

**Riesgos que siguen abiertos:** la latencia de ruteo de Windows (se resuelve o mata el proyecto en
M0) · la "phasiness" del phase vocoder (se evalúa al oído; el A/B está en la UI) · si N = 1024
basta para voz grave (el conmutador existe; la decisión es de oído, con los datos de M5) · el
abandono por curva de C++ (mitigado por el ritmo de milestones).
