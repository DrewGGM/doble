# Changelog

Formato basado en [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/).

## [No publicado]

### Añadido — 2026-12-20 · cobertura y cierre (M7)
- Job `coverage` en la CI: clang-cl con la instrumentación de LLVM sobre `mv_tests` y
  `tools/cobertura_dsp.py`, que falla por debajo del 85 % de ramas en `src/dsp/` o del 95 % en
  `SafetyLimiter`. Medido: 94.4 % (151 de 160) y 100 %.
- `RtRules.cmake` prohíbe en el hilo de audio `for (;;)`, `while (true)`, `do … while` y `goto`.
  La casilla de §4.1 «todo bucle acotado» sigue desmarcada: la cota de un bucle con condición no
  la ve una comprobación léxica.
- Blueprint con el estado de M6 y M7; README con todo lo pendiente de verificación manual.

### Arreglado — 2026-12-20 · revisión independiente de M6 y del puente
- Un preset ya no toca el chunk, la trama, el tono previo ni el volumen: reiniciaba el proceso de
  inferencia, cambiaba la latencia del host o subía el volumen de golpe.
- El aliento no mete ruido en DC ni en Nyquist (era un retumbo de continua en el susurro).
- Los tooltips no se veían: faltaba la `TooltipWindow`.
- El medidor de carga se quedaba en rojo para siempre tras el primer xrun; ahora el rojo dura 5 s
  tras cada uno nuevo y el contador sigue a la vista.
- Volver a elegir el mismo preset lo vuelve a cargar, y guardar uno ya no deja la descripción del
  anterior.
- `RtRules.cmake` busca `goto` como palabra y tiene un test propio con un bucle sin cota de cada
  forma; el test `[perf]` mide el Modo Cuerpo con el aliento y la micro-variación encendidos.

### Arreglado — 2026-12-20 · el puente del Modo Identidad
- El anillo de entrada y las ranuras de salida eran una carrera de datos formal (un lado leía
  mientras el otro escribía y luego descartaba la copia): las muestras compartidas son atómicas.
- El trabajador daba a cada conversión hasta dos bloques más de plazo del que de verdad quedaba;
  ahora estima el reloj de la entrada y no espera respuestas que ya no pueden sonar.
- Un latido del intérprete viejo en los milisegundos en que aún muere pasaba por el arranque del
  nuevo; el latido lleva ahora la generación del lanzamiento (contrato de la memoria compartida v2).
- Un `prepareToPlay` desde otro hilo congelaba la ventana mientras paraba el proceso de inferencia:
  el ciclo de vida del puente tiene su propio lock y el temporizador no lo espera. Desde el hilo de
  mensajes (el standalone) parar sigue ocupándolo lo que tarde el proceso en cerrarse (ADR-009).

### Añadido — 2026-12-20 · M6, presets y medidor de carga
- Presets JSON en `%APPDATA%/Doble/presets` y cinco de fábrica (Gigante, Pequeño, Otro cuerpo,
  Ardilla, Susurro), cada uno con lo que hace acústicamente a la vista. Un preset define la voz
  entera: lo que no trae va a su valor por defecto; el pánico, el chunk, la trama, el tono previo
  y el volumen nunca viajan (ADR-012).
- Medidor de carga al pie de la ventana: el bloque más caro de cada décima de segundo, en % del
  presupuesto y en µs, ámbar por encima del 70 %, y la cuenta de xruns (FR-28).

### Añadido — 2026-12-20 · M6, el aliento y la micro-variación
- `BreathNoise`: aliento como ruido de fase al azar en el residuo, conformado por la envolvente
  desplazada, con mezcla de igual potencia. Al 100 % es un susurro con el mismo nivel y la misma
  vocal (ADR-011).
- `PitchJitter`: micro-variación del F0 por ruido lento (un punto cada 125 ms, unido por coseno),
  hasta ±2 %.
- Los diales de aliento y micro-variación vuelven a estar activos. Test de que un estado guardado
  antes de M6 sigue cargando y ahora suena con ellos.

### Añadido — 2026-12-20 · M5, las formantes independientes
- `formantShift` actúa: la envolvente se reescala por su lado y multiplica al residuo desplazado.
  Test 4 del blueprint en verde con N = 1024 y 2048.
- Conmutador de trama N = 1024 / 2048 (`fftSize`, ADR-003) con el audio en marcha y la latencia
  nueva declarada al host.
- Medido: con N = 2048 las formantes se mueven de forma menos completa en voces de 120 y 200 Hz
  (ADR-010); un bloque cuesta del 5 al 9 % de su presupuesto en el p99.

### Añadido — 2026-12-20 · M4, el tono
- `PhaseVocoder`: desplazamiento de tono sobre el residuo, llevando cada pico con su región a su
  frecuencia nueva, con bloqueo de fase por picos (parámetro `phaseLocking` para el A/B). El tono
  se suaviza trama a trama en 20 ms y, al volver a 0, la fase recupera la de la voz poco a poco.
- Arreglado tras la revisión: el desplazamiento entero de cada pico se redondeaba mal (el lóbulo
  podía quedar a casi un bin), el suavizado de 20 ms se quedaba en un paso con N = 2048, el
  detector de F0 diezma a tasas altas en vez de agrandar su FFT y no extrapola la parábola en el
  borde de la búsqueda.
- Test 3 del blueprint (220 Hz +12 st → 440 ± 2 Hz) y la prueba de que el tono no arrastra las
  formantes.

### Añadido — 2026-12-20 · M3, el laboratorio
- `SpectralEnvelope`: envolvente por liftrado cepstral con el orden como parámetro
  (`cepstralOrder`, 60 por defecto tras medir que con 40 los formantes bajos caían un bin abajo,
  ADR-010) y búsqueda de F1–F3.
- `PitchDetector`: F0 por el método de McLeod con autocorrelación por FFT; 0 en susurro y silencio.
- `BodyMode` reúne la STFT, la envolvente y el detector, y publica cada trama en `SpectrumFifo`
  (`juce::AbstractFifo`). `SpectrumView` dibuja el espectro en dB, la envolvente, F1–F3 y el F0
  detectado y el resultante, en los dos modos.
- Fuera `BreathGenerator.h`, una interfaz de M6 sin implementación. Los diales de aliento y
  micro-variación quedan desactivados hasta M6; sus parámetros siguen en el contrato.
- La ventana crece para el laboratorio. Arreglado de paso: el subtítulo salía con «Â·», y la línea
  de medidores y las cajas de valor salían en blanco sobre blanco.

### Arreglado — 2026-12-20 · pasada final del Modo Identidad
- `doble-infer` no se lanzaba con Windows encendido entre 24,8 y 49,7 días: el primer intento
  esperaba a un instante inicial de 0 comparado con signo.
- Un NaN, un Inf o un estallido devueltos por el modelo silenciaban el bloque entero, también en
  Modo Cuerpo; ahora ese chunk cae a seco. Lo no finito que entra del host se deja en cero.
- Un preset podía elegir una voz fuera de `%APPDATA%/Doble/voces`; lo impiden el plugin y
  `doble-infer`. La voz de un estado recuperado se aplica en el hilo de mensajes.
- `doble-infer`: una carga colgada ya no deja el proceso cargando para siempre, una respuesta de
  otra longitud cuenta como fallo, el tono previo se acota a ±24 st, la cuenta de fallos empieza
  de cero con cada voz, un resultado no finito cuenta como fallo y los perfiles de dos sesiones
  del mismo segundo no chocan. Fuera `DOBLE_VOCES` y `DOBLE_MODELOS`, que no documentaba nadie: el
  plugin sólo mira `%APPDATA%/Doble`.
- La región compartida no reutiliza un nombre que ya existe y el estado que publica `doble-infer`
  se valida antes de usarlo.
- Pruebas nuevas: la frontera exacta del margen del anillo de entrada, el flush frente a un
  resultado en camino, el fundido entre modos con una señal que lo distingue, los subnormales en
  `processBlock`, Esc, la rampa tras cambiar de dispositivo y `RtRules.cmake`, que comprueba en el
  código del hilo de audio las reglas de §4.1 que la trampa de asignaciones no ve.

### Añadido — 2026-12-20 · N1 a N4, el Modo Identidad
- **N1:** `doble-infer serve` atiende al plugin por memoria compartida con dos eventos con nombre.
  `InferenceBridge` lanza el proceso, lo vigila por latido, lo reinicia con espera creciente, y
  `doble-infer` se cierra solo si el plugin muere; `ChunkWorker` es el único que habla con él.
- **N2:** `IdentityStream` trocea con contexto, aplica un plazo por chunk, cose con medio Hann y
  cae a la voz seca cuando un resultado no llega, sin cola ni desfase (ADR-009).
- **N3:** biblioteca de voces en `%APPDATA%/Doble/voces` con cambio en caliente, tono previo a la
  inferencia, conmutador Cuerpo / Identidad con fundido y aviso si la inferencia cae a CPU.
- **N4:** grafos CUDA, IO binding y caché de F0: la inferencia baja de 75 a 21 ms de mediana. 140 ms
  de latencia algorítmica por defecto y 0.08 % de chunks perdidos en 300 s a tiempo real. La UI
  muestra latencia, perdidos, VRAM y el tiempo de inferencia que publica `doble-infer`, aparte del
  de ida y vuelta.

### Añadido — 2026-12-20 · N0, M1 y M2
- **N0:** `check_gpu.py` comprueba en el perfil de ONNX Runtime qué proveedor ejecutó cada nodo.
  El `onnxruntime-gpu` 1.32 oficial (CUDA 13) corre en sm_120. Nace `doble-infer`: descarga de
  pesos con SHA-256, exportación a ONNX, `VoiceConverter` y banco de medidas. Mediana de 53–60 ms
  y p99 de 63–90 ms por inferencia con 1 s de contexto.
- **M1:** volumen con rampa, suite `mv_plugin_tests` que audita `processBlock` entero, contrato
  de `parameterID`, guardado de estado y smoke de tasas y bloques. CI con formato, clang-tidy,
  warnings como errores, AddressSanitizer y pluginval al nivel 10 (ADR-008).
- **M2:** `StftEngine` con reconstrucción < −60 dBFS y latencia exacta de N, `SafetyLimiter` con
  TDD, camino seco alineado, bypass del host con latencia, `reset()` con rampa de entrada, aviso
  de fallo y de entrada saturada, pánico con Esc.

### Arreglado — 2026-12-20
- El botón de pánico no conmutaba: faltaba `setClickingTogglesState`.
- La rampa de entrada se gastaba durante la latencia y la voz entraba de golpe.

### Añadido — 2026-09-04 · andamiaje de M1
- Blueprint completo: PRD con 31 requisitos funcionales, 5 ADRs, plan de 8 hitos.
- Build system CMake con targets Standalone y VST3 desde un único `AudioProcessor`.
- Núcleo `mv_core` aislado de JUCE salvo `juce_dsp`, testeable sin tarjeta de sonido.
- Layout de parámetros (`ParameterLayout`) con los 6 parámetros del PRD más pánico.
- UI mínima con codificación de color fuente/filtro.
- Suite de tests con Catch2 y la trampa de asignaciones `ScopedAllocationTrap`.
- CI de Windows: configurar, compilar, testear, empaquetar.
- Guía de ruteo de audio y protocolo de medición de latencia para M0.
- Cuaderno de acústica (`dsp-notes.md`) con los experimentos de cada milestone.

### Estado conocido
- **Nada de este código ha sido compilado todavía.** Primera tarea de M0.
- `StftEngine`, `SafetyLimiter` y `VoiceEngine` son stubs. Sus tests están **en rojo** a
  propósito: es el punto de partida de TDD que exige el blueprint.
- `SpectralEnvelope`, `PhaseVocoder`, `PitchDetector` y `BreathGenerator` son sólo interfaces.
- `pluginval` está comentado en la CI hasta que el motor haga algo (M2).

### Cambiado
- ADR-001 enmendado: se descarta Pamplejuce como punto de partida a favor de un CMake propio.
  Razón en `docs/02-ADRs.md`.

### Cambiado — 2026-09-04 · el proyecto pasa a llamarse **Doble** y amplía su alcance
- **Objetivo principal nuevo:** clonado de voz en tiempo real (Modo Identidad). El modulador DSP
  original se conserva como Modo Cuerpo, la única vía por debajo de 35 ms.
- ADR-006: dos modos, con la arquitectura de fallback que los hace un solo producto.
- ADR-007: la inferencia vive en un proceso Python aparte, no dentro del plugin. Las builds de
  ONNX Runtime con kernels Blackwell son wheels de Python; compilar la vía C++ desde fuente no
  compensa.
- PRD v0.2.0: Goals reordenados, métricas nuevas, `FR-32` a `FR-42`, riesgos de la vía neuronal.
- Plan reordenado. Camino crítico: N0 → M0 → M1 → M2 → N1 → N2 → N3 → N4.
  **M4 y M5 dejan de ser prerrequisito y pasan a opcionales.**
- Añadido `tools/n0-spike/check_gpu.py`.
- Repositorio renombrado de `modulador-voz` a `doble`.

### Hardware verificado — 2026-09-04
NVIDIA GeForce RTX 5060 Laptop · 8 GB VRAM · **compute capability 12.0 (Blackwell, sm_120)** ·
driver 572.97 · AMD Ryzen 7 260 (8C/16T) · 31 GB RAM.

**Consecuencia:** el `onnxruntime-gpu` oficial de PyPI sólo trae kernels hasta sm_89/sm_90. En esta
tarjeta el proveedor CUDA no carga y **cae a CPU en silencio**, sin error. Es el riesgo número uno
del Modo Identidad y lo que verifica el spike N0.

### Arreglado — 2026-09-04 · la build funciona y la CI está verde
- `RtSafety.h` declaraba `operator new`/`delete` globales como `inline` en un header: prohibido
  por el estándar para funciones de reemplazo, y violación de ODR al incluirlo desde varias
  unidades. Movido a `RtSafetyGlobals.cpp`, con las variantes `nothrow` y *sized* que faltaban.
- Faltaba `<algorithm>` en los tres archivos de test y `<cmath>` en `ParameterLayout.h`.
- Retirado `/W4 /WX` de `mv_core`: `juce_dsp` compila sus propias fuentes dentro del target, así
  que warnings-as-errors se aplicaba al código de JUCE. Anotado cómo recuperarlo.
- Tests pendientes marcados `[!mayfail]`. Estaban rojos por diseño (TDD), pero eso dejaba la CI
  roja desde el primer commit — justo lo que ADR-001 quería evitar. Ahora se ejecutan y reportan
  su fallo sin tumbar la suite. **Al implementar, quitar el tag.**
- CI: sin generador fijo (`windows-latest` trae VS 18 2026) y `LANGUAGES C CXX` para JUCE.
- Nueva opción `MV_BUILD_PLUGIN=OFF` para compilar sólo el núcleo sin toolchain gráfico.

**Estado verificado:** configura, compila VST3 + Standalone, 12/12 tests ejecutados, artefacto de
6 MB. Ocho tests reportan fallo por dentro: es el estado rojo de TDD del que parte M2.

**Toolchain:** JUCE tiene `#error "MinGW is not supported"`. Hace falta Visual Studio 2022 o
superior; en esta máquina **no está instalado todavía**.
