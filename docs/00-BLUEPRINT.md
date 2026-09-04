# Modulador de Voz — Blueprint

> Documento de traspaso único, previo a escribir código.
> Modo: **Standard**. Fecha: 2026-09-03.
> Fases 1 y 2 detalladas en [`01-PRD.md`](01-PRD.md) y [`02-ADRs.md`](02-ADRs.md).

---

## 1. Problema y usuarios

Cambiar la voz en tiempo real en Discord y juegos, y a la vez entender la acústica de la voz.
Las herramientas actuales desplazan tono y formantes juntos —el efecto chipmunk— y no explican
nada. La tesis del proyecto: **separar la fuente glotal del filtro del tracto vocal, y darle a
cada una su propio control observable.**

Usuario primario y único: Andrew. Sin experiencia previa en C++ ni en audio.

---

## 2. Especificación

Ver [`01-PRD.md`](01-PRD.md) — 31 requisitos funcionales, 8 historias de usuario, 8 casos borde,
métricas con baseline y objetivo, y non-goals explícitos.

**Resumen de alcance:** mono in/out · pitch ±12 st · formantes ±12 st independientes · aliento ·
jitter · limitador de seguridad · espectro con envolvente y F1/F2/F3 · presets · Standalone + VST3
· Windows 11.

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
  dsp/                        ← núcleo funcional puro. Cero JUCE UI, cero asignaciones, testeable solo.
    StftEngine.h/.cpp           ventaneo Hann, buffers circulares, hop, overlap-add, COLA
    SpectralEnvelope.h/.cpp     cepstrum: estimar envolvente y reescalarla en frecuencia
    PhaseVocoder.h/.cpp         avance de fase, unwrapping, bloqueo por picos, shift del residuo
    PitchDetector.h/.cpp        F0 por autocorrelación normalizada
    BreathGenerator.h/.cpp      ruido conformado por la envolvente actual
    SafetyLimiter.h/.cpp        scrub de NaN/Inf + limitador de picos  ← criticidad ALTA
  engine/
    VoiceEngine.h/.cpp          orquesta la cadena, posee todos los buffers preasignados
    EngineParameters.h          POD con los valores ya suavizados (snapshot por bloque)
  plugin/
    VoiceModProcessor.h/.cpp    juce::AudioProcessor: APVTS, prepareToPlay, processBlock
    ParameterLayout.h           definición única de parámetros  ← el "contrato de API"
  ui/
    VoiceModEditor.h/.cpp
    SpectrumView.h/.cpp         consume el AbstractFifo que llena el hilo de audio
    ParameterPanel.h/.cpp
tests/
  dsp/                          Catch2, sin dispositivo de audio
```

**Regla de dependencia (se verifica en revisión):** `dsp/` **no incluye ningún header de JUCE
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
 │    f0        = PitchDetector::estimate(frame)                    // solo UI + jitter
 │    residual' = PhaseVocoder::shift(residual, fases, pitchRatio · jitterMod)
 │    env'      = SpectralEnvelope::warp(env, formantRatio)
 │    residual" = BreathGenerator::mix(residual', breath, env')
 │    spectrum' = (env' · residual") · e^{jφ'}
 │    out       = ifft(spectrum') · hann
 │    outputFifo.overlapAdd(out, H)
 ├─ mezclar dry (retrasado N muestras) / wet
 ├─ SafetyLimiter::process()                         // NaN scrub + techo −1 dBFS
 └─ uiFifo.tryPush(espectro, f0, µs)                 // no bloqueante
```

Las dos líneas marcadas FUENTE y FILTRO son el proyecto entero. Todo lo demás es andamiaje.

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

### 3.8 Lo que deliberadamente NO se construye todavía

- Conversión de voz neuronal / clonado de una persona concreta.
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

Todo lo que sigue se verifica en cada revisión, y lo primero está automatizado desde M1.

- [ ] Cero `new` / `delete` / `malloc` en `processBlock` — incluye `std::vector::push_back` y
      `resize`, `std::string`, y `std::function` con captura grande.
- [ ] Cero mutex, locks o variables de condición.
- [ ] Cero E/S de archivo. Cero `DBG()` y cero logging.
- [ ] Cero excepciones; `noexcept` donde corresponda.
- [ ] Cero llamadas a la UI o al sistema operativo.
- [ ] Todo bucle acotado por constantes fijadas en `prepare`.
- [ ] `juce::ScopedNoDenormals` al entrar en `processBlock`.
- [ ] Todos los buffers reservados en `prepareToPlay(sampleRate, maxBlockSize)`.
- [ ] Parámetros vía `std::atomic<float>*` cacheados en el constructor.
- [ ] Comunicación audio → UI únicamente por `juce::AbstractFifo`.

### 4.2 Seguridad auditiva — no negociable

Un bug de DSP no devuelve un 500: mete ruido a fondo de escala en tus audífonos. Esto es real y
puede dañar el oído.

- Limitador de picos con techo en −1 dBFS como **última** etapa, **no desactivable**.
- Scrub de NaN/Inf: si `!std::isfinite(x)` en cualquier muestra, se silencia el bloque completo y
  se enciende una bandera de fallo visible.
- Botón y atajo de **pánico** que silencian al instante.
- Rampa de entrada de 50 ms al arrancar el audio y tras cualquier cambio de dispositivo.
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
  y se cuenta. Objetivo: cero xruns por hora (`FR-28`).
- **Logging:** existe, pero el hilo de audio sólo empuja eventos a un FIFO; el hilo de UI lo drena
  y escribe.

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

Cada milestone termina en **algo audible el mismo día**. Es la única defensa real contra el
abandono de un proyecto personal.

### M0 — Spike de viabilidad · 1 semana · **no escribas DSP todavía**

| Tarea | Salida |
|---|---|
| T0.1 | Visual Studio 2022, CMake y Git instalados. Pamplejuce clonado, compilando, abriendo en standalone y en Reaper. |
| T0.2 | VoiceMeeter Banana instalado (VB-CABLE como plan B). Cadena micro → app → cable → Discord montada. |
| T0.3 | **Medir la latencia round-trip real** con un click y grabación en bucle, usando un passthrough puro. |

> **Puerta M0 — si no consigues ≤ 35 ms con passthrough puro, el proyecto cambia de forma. No se
> sigue programando: se rediseña.** Este es el mayor riesgo del proyecto y por eso va primero.

### M1 — Andamiaje · 1 semana

T1.1 Proyecto propio desde Pamplejuce, renombrado, targets VST3 + Standalone ·
T1.2 APVTS con dos parámetros (gain, bypass) y UI mínima ·
T1.3 CI verde: build + format + tests + pluginval ·
T1.4 **Test de RT-safety funcionando** sobre un `processBlock` trivial.
**Entregable audible:** pasas tu voz a Discord con control de volumen.

### M2 — Infraestructura STFT · 1–2 semanas · *la parte difícil*

T2.1 `StftEngine`: buffers circulares, ventana Hann, hop N/4 ·
T2.2 TDD hasta verde del **test 1** (reconstrucción perfecta) ·
T2.3 Manejo de bloques arbitrarios (**test 6**) ·
T2.4 `SafetyLimiter` con TDD (**test 5**, criticidad ALTA) integrado al final de la cadena.
**Entregable:** passthrough que va y vuelve del dominio de la frecuencia sin que se note.

### M3 — Envolvente espectral · 1 semana · **el laboratorio**

T3.1 `SpectralEnvelope::estimate` por cepstrum y liftrado ·
T3.2 `SpectrumView` con espectro + envolvente superpuesta, vía FIFO lock-free ·
T3.3 `PitchDetector` y lectura de F0 en pantalla ·
T3.4 Marcadores F1/F2/F3.
**Entregable:** dices "iiii" y "aaaa" y **ves las formantes moverse**. Aquí es donde entiendes la
voz — antes incluso de poder modificarla.

### M4 — Desplazamiento de tono · 1–2 semanas

T4.1 `PhaseVocoder`: avance de fase, unwrapping, síntesis ·
T4.2 TDD del **test 3** ·
T4.3 Bloqueo de fase por picos, comparando A/B contra la versión sin bloqueo ·
T4.4 Suavizado de parámetros.
**Entregable:** cambias tu tono. Notarás el efecto chipmunk — y ahora sabrás exactamente por qué.

### M5 — Formantes independientes · 1 semana · **la tesis**

T5.1 `SpectralEnvelope::warp` con interpolación en frecuencia ·
T5.2 Separar residuo y envolvente antes del shift, recombinar después ·
T5.3 TDD del **test 4** ·
T5.4 Conmutador FFT 1024 / 2048 y decisión sobre el valor por defecto (ADR-003).
**Entregable:** suenas grave sin sonar hueco, y agudo sin sonar a ardilla. **Aquí el proyecto
cumple su razón de ser.**

### M6 — Carácter y usabilidad · 1 semana

T6.1 `BreathGenerator` con ruido conformado por la envolvente · T6.2 Jitter de F0 ·
T6.3 Bypass A/B con compensación de latencia · T6.4 Presets JSON y cinco de fábrica documentados ·
T6.5 Medidor de carga y contador de xruns.
**Entregable:** la herramienta que realmente usas.

### M7 — Cuaderno y cierre · 3 días

T7.1 `docs/dsp-notes.md` con capturas de espectro antes/después de cada parámetro ·
T7.2 README con la guía de ruteo paso a paso · T7.3 ADRs cerrados.
**Entregable:** el conocimiento queda escrito, no sólo en tu cabeza.

### Paralelizable
`T3.2` (vista del espectro) puede avanzar con datos sintéticos mientras `T3.1` está en curso.
`T7.x` conviene irlo escribiendo desde M3, no dejarlo al final.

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

**Riesgos que siguen abiertos:** la latencia de ruteo de Windows (se resuelve o mata el proyecto en
M0) · la "phasiness" del phase vocoder (se evalúa en M4) · si N = 1024 basta para voz grave (se
decide en M5) · el abandono por curva de C++ (mitigado por el ritmo de milestones).
