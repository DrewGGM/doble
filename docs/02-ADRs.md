# Registro de Decisiones de Arquitectura (ADR)

| ID | Título | Estado | Fecha |
|---|---|---|---|
| ADR-001 | C++ con JUCE 8 como framework | Aceptada · **enmendada 2026-09-04** | 2026-09-03 |
| ADR-002 | Phase vocoder STFT + envolvente cepstral como motor | Aceptada | 2026-09-03 |
| ADR-003 | N = 1024 / H = 256 como punto de latencia por defecto | Aceptada | 2026-09-03 |
| ADR-004 | APVTS + atómicos como única frontera UI ↔ audio | Aceptada · **enmendada 2026-12-20** | 2026-09-03 |
| ADR-005 | App standalone + cable virtual como ruta de entrega | Aceptada | 2026-09-03 |
| ADR-006 | Dos modos: Cuerpo (DSP) e Identidad (neuronal) | Aceptada | 2026-09-04 |
| ADR-007 | Inferencia en un proceso Python aparte, no dentro del plugin | Aceptada · **nota 2026-12-20** | 2026-09-04 |
| ADR-008 | Baseline de calidad aplicable con MSVC y JUCE | Aceptada | 2026-12-20 |
| ADR-009 | Troceado, plazos y puente del Modo Identidad | Aceptada · **enmendada 2026-12-20** | 2026-12-20 |
| ADR-010 | El Modo Cuerpo: envolvente, F0, tono y laboratorio | Aceptada | 2026-12-20 |
| ADR-011 | El carácter: aliento y micro-variación | Aceptada | 2026-12-20 |
| ADR-012 | Presets y medidor de carga | Aceptada | 2026-12-20 |

---

## ADR-001: C++ con JUCE 8 como framework

### Contexto
Un desarrollador, sin experiencia previa en C++ ni en programación de audio, viniendo de
JavaScript y Python. El requisito es audio en tiempo real por debajo de 35 ms, entregado a la vez
como aplicación de escritorio y como plugin. Escribir desde cero la E/S de audio, la UI, el
sistema de parámetros, la serialización de estado y el empaquetado de plugin equivaldría a meses
antes de oír el primer sonido — y es exactamente el punto donde un proyecto personal muere.

### Decisión
C++17 con **JUCE 8**, gestionado por CMake, partiendo de la plantilla **Pamplejuce** (JUCE 8 +
CMake + Catch2 + pluginval + GitHub Actions ya integrados).

### Consecuencias

**Positivas**
- Un único `AudioProcessor` genera el ejecutable standalone y el VST3 sin código duplicado.
- Trae resuelto lo que no aporta aprendizaje: dispositivos de audio, buffers, widgets, FFT
  (`juce::dsp::FFT`), FIFOs lock-free (`juce::AbstractFifo`), guardado de estado.
- Es el estándar de facto de la industria: casi todo tutorial, foro y ejemplo de DSP que
  encuentres estará en JUCE. Con cero experiencia previa, la densidad de documentación es el
  factor decisivo.
- Pamplejuce aporta CI, tests y validación desde el commit uno.

**Negativas**
- C++ sin red de seguridad: punteros colgantes y desbordes son errores silenciosos. Se mitiga con
  AddressSanitizer y UBSan en la build de depuración.
- JUCE es un framework grande; hay que resistir la tentación de usarlo dentro del núcleo DSP.
- Licencia dual GPLv3 / comercial. Sin fricción para uso personal no distribuido; hay que
  revisarla antes de publicar binarios cerrados.

**Riesgos**
- CMake y MSVC son un choque frontal viniendo de `npm install`. Mitigación: la plantilla ya
  compila; el hito M0 es exactamente "que compile y suene", nada más.

### Alternativas consideradas
1. **Rust + nih-plug** — memoria segura por diseño, muy atractivo para audio en tiempo real
   (el borrow checker previene justo la clase de bug que más duele aquí). Rechazada: mucha menos
   documentación y muchos menos ejemplos de DSP; sin experiencia previa, la escasez de material
   pesa más que la seguridad del lenguaje. Reconsiderable en un segundo proyecto.
2. **C++ + miniaudio, sin framework de plugin** — más pequeño y "desnudo", se aprende más DSP
   puro. Rechazada: obliga a construir a mano la UI, los parámetros y los presets — trabajo que no
   enseña nada sobre la voz y que retrasa semanas el primer sonido.
3. **Python + sounddevice** — iteración rapidísima y el mejor ecosistema de análisis de voz.
   Rechazada por el requisito explícito de tiempo real de baja latencia: el GIL y el recolector de
   basura hacen imposible garantizar un hilo de audio sin bloqueos.

### Enmienda 2026-09-04 — se descarta Pamplejuce como punto de partida

Al montar el repositorio, la plantilla Pamplejuce resultó peor opción de la esperada para este
caso concreto, por dos razones:

1. **Su CI está pensada para publicar un producto multiplataforma.** Trae notarización de macOS,
   Azure Trusted Signing y matriz de tres sistemas operativos. En un repo privado sin ninguno de
   esos secrets, el workflow falla en rojo desde el primer commit. Una CI roja el día uno es
   exactamente lo que hace abandonar un proyecto personal — el riesgo que ADR-001 pretendía
   mitigar.
2. **Añade una capa de CMake propia (CPM, módulos, macros) que hay que aprender además de JUCE.**
   Para alguien con cero experiencia en C++, un `CMakeLists.txt` de 70 líneas que puede leer
   entero vale más que una plantilla que le funciona sin entender por qué.

**Lo que se hace en su lugar:** CMake escrito a mano, JUCE como submódulo en `libs/JUCE`, Catch2
por `FetchContent`, y CI de un solo job en Windows. `pluginval` queda comentado en el workflow
hasta M2, porque validar un passthrough vacío da una falsa sensación de seguridad.

El resto de ADR-001 —C++ con JUCE 8, y el rechazo de Rust, miniaudio y Python— se mantiene sin
cambios. Pamplejuce sigue siendo una buena referencia para consultar cómo resuelven ellos la CI
cuando llegue el momento de empaquetar en M7.

---

## ADR-002: Phase vocoder STFT + envolvente cepstral como motor

### Contexto
El requisito central (`FR-9`, `FR-10`, US-2) es desplazar **tono y formantes de forma
independiente** en tiempo real. Esa independencia es literalmente el modelo fuente–filtro de la
producción de voz: la fuente glotal aporta F0, el tracto vocal aporta las resonancias. El
algoritmo elegido determina si el proyecto cumple su tesis o se queda en un pitch shifter más.

### Decisión
Motor **STFT** (Hann, overlap-add) con esta cadena por trama:
1. Estimar la **envolvente espectral** por liftrado cepstral pasa-bajos → representa las formantes.
2. Dividir la magnitud por la envolvente → obtener el **residuo de excitación**, que lleva la
   estructura armónica y por tanto F0.
3. Desplazar el tono **sólo sobre el residuo**, por phase vocoder con avance de fase corregido y
   bloqueo de fase por picos espectrales.
4. Reescalar la **envolvente** sobre el eje de frecuencia por un factor independiente.
5. Recombinar, sintetizar y hacer overlap-add.

Este es el enfoque descrito en la literatura de pitch shifting con preservación de formantes
(Lenarczyk, *Interspeech 2017*) e implementado en `jurihock/stftPitchShift`, que se usará como
referencia auditiva de contraste — nunca como dependencia.

### Consecuencias

**Positivas**
- Cada parámetro tiene un correlato físico directo: `pitchShift` es la tensión de las cuerdas
  vocales, `formantShift` es la longitud del tracto vocal. Esto es exactamente lo que hace que el
  proyecto enseñe algo.
- La envolvente que se calcula para procesar es la misma que se dibuja en pantalla: la
  visualización sale gratis, y muestra el estado real del motor, no una aproximación aparte.
- El mismo residuo sirve para inyectar aliento conformado espectralmente (`FR-15`).
- Se apoya en `juce::dsp::FFT`, muy optimizado.

**Negativas**
- El phase vocoder introduce "phasiness" característica. Se mitiga con bloqueo de fase por picos,
  no se elimina del todo.
- Coste computacional mayor que TD-PSOLA (dos FFT por trama más el cepstrum, que añade otras dos).
- El orden del liftrado es un compromiso: bajo alisa demasiado y pierde formantes; alto empieza a
  capturar los armónicos y contamina el residuo.

**Riesgos**
- Los transitorios (consonantes oclusivas: p, t, k) se emborronan. Aceptado en esta versión;
  documentado como limitación conocida.

### Alternativas consideradas
1. **TD-PSOLA** — latencia mínima y muy bajo coste de CPU, excelente calidad sobre voz monofónica.
   Rechazada: depende de detectar marcas de pitch fiables (frágil con ruido de fondo y susurros) y
   desplazar formantes requiere añadir encima un análisis LPC. No hay una envolvente que dibujar
   de forma natural.
2. **LPC (source–filter clásico en el dominio del tiempo)** — es el modelo fuente–filtro
   canónico y conceptualmente el más limpio. Rechazada como motor principal: el filtro de síntesis
   puede volverse inestable al modificar los coeficientes, lo cual es peligroso (ruido a volumen
   máximo). Es un buen candidato para un experimento posterior en el cuaderno.
3. **Conversión de voz neuronal (RVC / so-vits-svc)** — calidad muy superior y permite sonar como
   otra persona. Rechazada por dos razones: exige GPU y añade 50–200 ms de latencia, y sobre todo
   es una caja negra que no enseña **nada** sobre acústica de la voz. Contradice el objetivo 2.
4. **Simple resampling (pitch + formantes juntos)** — trivial de implementar. Rechazada: es
   exactamente el efecto chipmunk que el proyecto existe para evitar. Se implementará igualmente
   como *baseline* de comparación en el cuaderno.

---

## ADR-003: N = 1024 / H = 256 como punto de latencia por defecto

### Contexto
La latencia algorítmica de una STFT es igual al tamaño de ventana. A 48 kHz: N = 1024 son
21.3 ms; N = 2048 son 42.7 ms. El presupuesto total es 35 ms, del que el driver ya consume entre
5 y 10 ms de ida y vuelta. Al mismo tiempo, la resolución en frecuencia es sampleRate/N: 46.9 Hz
con 1024 — grueso frente a un F0 masculino de 85–150 Hz, lo que degrada la detección de picos del
phase vocoder en voces graves.

### Decisión
Por defecto **N = 1024, H = 256** (solape del 75 %), ventana Hann. Se expone un conmutador de
calidad que permite **N = 2048** para uso en contextos donde la latencia importa menos (grabación,
OBS con retardo). El cambio de N reconstruye los buffers fuera del hilo de audio.

### Consecuencias

**Positivas**
- 21.3 ms de latencia algorítmica dejan margen suficiente dentro del presupuesto de 35 ms.
- El solape del 75 % cumple COLA con Hann, permitiendo reconstrucción perfecta (`FR-6`) — que es
  el test más importante de todo el proyecto.
- Tener el conmutador convierte un compromiso invisible en algo que puedes **oír**: es en sí mismo
  material del cuaderno de acústica.

**Negativas**
- 46.9 Hz de resolución es marginal para voz grave. Puede aparecer ondulación de tono.
- El solape del 75 % implica cuatro FFT por cada N muestras: es el mayor consumo de CPU del motor.

**Riesgos**
- Si en M5 la calidad a 1024 resulta inaceptable con tu voz, el valor por defecto pasa a 2048 y hay
  que renegociar el objetivo de latencia. **Este es el punto de decisión explícito de M5.**

### Alternativas consideradas
1. **N = 512** — 10.7 ms, latencia excelente. Rechazada: 93.75 Hz de resolución es inservible para
   separar armónicos de voz; la envolvente cepstral quedaría sin datos suficientes.
2. **N = 2048 por defecto** — mejor calidad. Rechazada como valor por defecto: 42.7 ms ya excede
   por sí sola el presupuesto total.
3. **Solape del 50 % (H = N/2)** — la mitad de CPU. Rechazada: con Hann al 50 % la reconstrucción
   es peor bajo modificación de fase, y aparecen artefactos de modulación.

---

## ADR-004: APVTS + atómicos como única frontera UI ↔ audio

### Contexto
En este proyecto no hay frontera de red ni de servicio. **La única frontera arquitectónica real es
la que separa el hilo de UI del hilo de audio**, y es la que causa el 90 % de los bugs graves en
audio: un bloqueo, una asignación de memoria o una excepción en el hilo de audio produce un click
audible o un corte, no un error en un log.

### Decisión
- Los parámetros viven en un `juce::AudioProcessorValueTreeState` (APVTS), definidos en un único
  `ParameterLayout.h`.
- El hilo de audio lee **exclusivamente** punteros `std::atomic<float>*`, obtenidos con
  `apvts.getRawParameterValue(...)` y **cacheados en el constructor** — nunca buscados por cadena
  dentro de `processBlock`.
- Al inicio de cada `processBlock` se toma un **snapshot** de esos atómicos en una estructura POD
  `EngineParameters` local. El resto del bloque usa el snapshot, de modo que ningún parámetro
  cambia a mitad de trama.
- El sentido inverso (audio → UI: espectro, F0, xruns, carga) va por un `juce::AbstractFifo`
  lock-free. Si el FIFO está lleno, el hilo de audio **descarta** el dato; jamás espera.
- La UI nunca lee estado del motor directamente.

### Consecuencias

**Positivas**
- Una sola regla, fácil de auditar en revisión: *si aparece un `juce::String`, un lock o un `new`
  bajo `processBlock`, es un bug.*
- El snapshot por bloque hace el procesado determinista y por tanto testeable: mismo audio y mismo
  `EngineParameters` producen siempre la misma salida.
- Desacopla por completo la tasa de refresco de la UI de la del audio.

**Negativas**
- Los parámetros sólo se actualizan en frontera de bloque, no por muestra. Irrelevante aquí, ya
  que la interpolación de 20 ms (`FR-18`) suaviza igualmente.
- Hay que escribir el FIFO de visualización a mano en vez de leer el estado directamente.

**Riesgos**
- Es fácil violar la regla sin darse cuenta (`std::vector::push_back`, `std::function` con captura
  grande, `DBG()`). Mitigación: el test automatizado de RT-safety que instrumenta `operator new`
  durante `processBlock`, incluido desde M1.

### Alternativas consideradas
1. **Mutex sobre un struct compartido** — obvio y familiar viniendo de otros lenguajes.
   Rechazada categóricamente: un mutex en el hilo de audio puede provocar inversión de prioridad y
   un corte audible. Es *el* error clásico de principiante en audio.
2. **Cola de mensajes UI → audio** — más flexible, permite comandos además de valores. Rechazada
   por YAGNI: con parámetros escalares los atómicos bastan, y APVTS ya resuelve gratis la
   automatización del host y la serialización de estado.

### Enmienda 2026-12-20 — escalares por atómico, flujos por FIFO

El `AbstractFifo` es para flujos (tramas de espectro, eventos). Un indicador escalar que la UI
sólo necesita leer en su último valor —bandera de fallo del limitador, entrada saturada,
contadores— viaja como `std::atomic` con orden relajado, igual que los parámetros en sentido
contrario. Sigue sin haber locks ni lecturas de estado no atómico desde la UI.

---

## ADR-005: App standalone + cable virtual como ruta de entrega

### Contexto
El caso de uso es "que en Discord me oigan modulado". Discord sólo permite elegir un dispositivo
de entrada; no acepta plugins. Hace falta que la voz procesada aparezca ante el sistema operativo
como un micrófono.

### Decisión
La ruta principal es la **aplicación standalone** capturando el micrófono real y escribiendo en un
**cable de audio virtual**, con Discord configurado para escuchar la salida de ese cable.
**VoiceMeeter Banana** es la opción recomendada; VB-CABLE queda como alternativa. El VST3 se
mantiene como target secundario para usarlo dentro de Reaper u OBS.

### Consecuencias

**Positivas**
- No requiere escribir un driver de audio (código en modo kernel, firma de controlador: fuera de
  alcance por completo).
- Funciona con cualquier aplicación que consuma un micrófono, no sólo Discord.
- VoiceMeeter añade además un mezclador y monitorización, útiles para depurar.

**Negativas**
- El usuario final (tú) debe instalar y configurar software de terceros. Requiere una guía paso a
  paso en el README.
- La latencia total ya no depende sólo de tu código: el cable virtual añade su propia.
- VB-CABLE presenta problemas documentados de latencia (más de 100 ms) en Windows 11.

**Riesgos**
- **Riesgo principal del proyecto entero.** Si la cadena de ruteo no baja de 35 ms, la premisa cae.
  Mitigación: el hito **M0 mide la latencia real con un passthrough puro antes de escribir DSP**.
  Si M0 falla, se rediseña — no se sigue programando.

### Alternativas consideradas
1. **Driver de audio virtual propio** — la experiencia más limpia, sin dependencias. Rechazada:
   desarrollo en modo kernel, firma de controlador, y un orden de magnitud más de complejidad que
   todo el resto del proyecto junto.
2. **Sólo plugin VST3 dentro de OBS** — cero instalación extra si ya usas OBS. Rechazada como ruta
   principal: obliga a tener OBS abierto y sólo alimenta el micrófono virtual de OBS. Se conserva
   como ruta secundaria porque el target VST3 sale gratis.
3. **Integración directa con la API de Discord** — Discord no expone ninguna API de procesado de
   audio de entrada. Técnicamente imposible.

## ADR-006: Dos modos — Cuerpo (DSP) e Identidad (neuronal)

### Contexto

El objetivo del proyecto cambió el 2026-09-04. El PRD original perseguía un modulador que
cambiara el timbre de la voz conservando la identidad del hablante. El objetivo real, una vez
explorado, es **sonar como un personaje concreto en tiempo real** — clonado de voz.

Eso obliga a revisar el ADR-002, que rechazó explícitamente la conversión neuronal por dos
razones: exige GPU y es una caja negra que no enseña acústica. Ambas siguen siendo ciertas. Lo que
cambió no son los hechos, sino el peso relativo de los objetivos: el objetivo 1 (una herramienta
que use de verdad) pasó por delante del objetivo 2 (entender el mecanismo).

Hardware verificado en la máquina de destino: **NVIDIA GeForce RTX 5060 Laptop, 8 GB VRAM,
compute capability 12.0 (Blackwell)**, AMD Ryzen 7 260 de 8 núcleos, 31 GB de RAM.

### Decisión

Un solo producto, **Doble**, con dos modos seleccionables:

| | **Modo Cuerpo** | **Modo Identidad** |
|---|---|---|
| Qué cambia | El tamaño aparente del aparato fonador | Quién parece que habla |
| Cómo | DSP fuente–filtro determinista | Conversión neuronal tipo RVC en GPU |
| Latencia | ≤ 35 ms | ~120–150 ms en el mejor caso |
| Hardware | Cualquiera | RTX 5060 + toolchain sm_120 |
| Comprensible | Entero, línea a línea | Caja negra |

**El Modo Identidad pasa a ser el objetivo principal.** El Modo Cuerpo se mantiene porque es la
única opción por debajo de 35 ms y porque su infraestructura de troceado y solape es compartida.

### Consecuencias

**Positivas**
- El objetivo declarado y el producto vuelven a coincidir. Un plan que persigue algo distinto de
  lo que el usuario quiere se abandona, por bueno que sea.
- Los dos modos comparten la mitad no trivial de la ingeniería: E/S de audio, buffers circulares,
  troceado, costuras, limitador de seguridad, ruteo a cable virtual.
- El detector de F0 de M3 sirve a los dos: la conversión neuronal también necesita F0.
- El Modo Cuerpo da una opción utilizable mientras el neuronal no esté listo, y una alternativa
  real cuando 150 ms sean demasiados.

**Negativas**
- Dos lenguajes en el mismo producto: C++ para el audio, Python para la inferencia (ver ADR-007).
- El objetivo 2 del PRD (entender el mecanismo) queda cubierto sólo por el Modo Cuerpo. Del Modo
  Identidad no se aprende acústica: se aprende a integrar un modelo.
- La métrica de latencia del PRD deja de ser única. Ahora hay dos presupuestos.

**Riesgos**
- **El principal:** `onnxruntime-gpu` oficial de PyPI no incluye kernels sm_120. En una Blackwell
  el proveedor CUDA no carga y **cae a CPU en silencio** — sin error, cincuenta veces más lento,
  aparentando funcionar. Mitigación: el spike **N0** verifica que `CUDAExecutionProvider` carga de
  verdad antes de escribir nada.
- Clonar la voz de una persona real para hacerla pasar por auténtica es fraude y tiene exposición
  legal. Uso personal entre gente que sabe que eres tú: sin problema. La frontera es si alguien
  puede creerse que es la persona real. Queda documentado, no se implementa ninguna salvaguarda
  técnica porque el proyecto no se distribuye.

### Alternativas consideradas

1. **Sólo DSP, como el PRD original.** Rechazada: no alcanza el objetivo real. Ningún ajuste de
   tono y formantes hace que suenes como una persona concreta.
2. **Sólo neuronal, tirar el DSP.** Rechazada por poco margen. Habría sido defendible, pero deja
   sin respuesta el caso de ≤ 35 ms y tira la infraestructura de audio, que hay que construir
   igualmente. El coste marginal de conservar el Modo Cuerpo, una vez existe M2, es bajo.
3. **Usar w-okada/voice-changer y no construir nada.** Rechazada como proyecto, **recomendada como
   paso previo**: instalarlo esta semana responde si el resultado gusta antes de invertir meses.
   No se construye para reemplazarlo, se construye para tener control sobre la latencia, el
   ruteo, el fallback y la interfaz.
4. **API de ElevenLabs.** Rechazada para uso en vivo: suma ida y vuelta de red a la inferencia, se
   paga por minuto, y sube a un tercero todo lo que digas en cada llamada. El PRD exige cero
   conexiones de red.

---

## ADR-007: Inferencia en un proceso Python aparte, no dentro del plugin

### Contexto

La primera intuición fue cargar el modelo con la API C++ de ONNX Runtime dentro del propio plugin
JUCE: sin IPC, sin segundo proceso, latencia mínima. Al investigar el soporte de Blackwell esa vía
resultó mucho más cara de lo esperado.

Las builds de ONNX Runtime con kernels sm_120 que existen hoy son **wheels de Python** publicadas
por la comunidad. Para la vía C++ habría que compilar ONNX Runtime desde fuente con CUDA 13 en
Windows — horas de toolchain, y con cero experiencia previa en C++ es donde el proyecto muere.

### Decisión

Dos procesos con una frontera limpia:

```
doble-audio  (C++ / JUCE)          doble-infer  (Python)
  hilo de audio, tiempo real    ←→   onnxruntime-gpu (build sm_120)
  buffers, troceado, costuras        modelo RVC, extracción de F0
  limitador, UI, ruteo               inferencia en la RTX 5060
              │                              │
              └──── memoria compartida ──────┘
                    (ring buffer, ~1–2 ms)
```

El coste de la IPC —uno o dos milisegundos con memoria compartida— es despreciable al lado de los
120 ms de inferencia. Optimizar ahí sería optimizar el 1 % del presupuesto.

**El hilo de audio nunca habla con Python.** Empuja a un FIFO lock-free y sigue. Un hilo
trabajador del lado C++ es el único que toca la memoria compartida.

### Consecuencias

**Positivas**
- Se usan las wheels sm_120 de la comunidad tal cual, sin compilar nada.
- Iterar sobre el modelo, la extracción de F0 o el preprocesado no requiere recompilar el plugin.
- Si el proceso de inferencia se cae o se cuelga, el audio **no se corta**: el lado C++ detecta el
  plazo incumplido y cae a la señal seca. Un fallo de la GPU deja de ser un fallo de audio.
- Permite sustituir el motor de inferencia más adelante sin tocar el lado de audio.

**Negativas**
- Dos lenguajes, dos entornos, dos formas de fallar. Hay que arrancar y supervisar un proceso hijo.
- Python en la cadena obliga a vigilar el recolector de basura: una pausa larga se traduce en un
  bloque perdido. Se mitiga con el fallback, no se elimina.
- Empaquetar es más incómodo. Irrelevante: el proyecto no se distribuye.

**Riesgos**
- Sincronización entre procesos mal hecha = clicks o desfase acumulado. Mitigación: el ring buffer
  compartido lleva marca de tiempo y el lado C++ descarta lo que llegue tarde en vez de encolarlo.

### Alternativas consideradas

1. **ONNX Runtime C++ en proceso.** Sigue siendo la opción de menor latencia y queda como
   optimización posterior si N4 demuestra que la IPC estorba — cosa que no se espera. Rechazada
   ahora por el coste de compilar ORT con CUDA 13 para sm_120.
2. **TorchScript / PyTorch C++ (LibTorch).** Mismo problema de Blackwell, y binarios enormes.
3. **Servidor HTTP local en vez de memoria compartida.** Rechazada: serializar audio a HTTP añade
   milisegundos y jitter por nada, cuando ambos procesos están en la misma máquina.

### Nota 2026-12-20 — lo que midió N0

La premisa técnica cambió: el `onnxruntime-gpu` oficial (1.32, CUDA 13) ya trae kernels sm_120, y
lo mismo vale para sus paquetes de C++. Compilar ONNX Runtime desde fuente ya no hace falta. La
decisión se mantiene por sus otras razones —un fallo de la GPU no es un fallo de audio, y se itera
el modelo sin recompilar el plugin—, pero la alternativa 1 deja de ser cara. N0 midió que el coste
por llamada lo domina el trabajo sobre el contexto, no la frontera entre procesos; si N4 demuestra
lo contrario, esa alternativa es la siguiente palanca.

---

## ADR-008: Baseline de calidad aplicable con MSVC y JUCE

### Contexto
El blueprint (§4.4) pide warnings como errores, clang-format, clang-tidy y sanitizers en Debug.
Tres choques con la realidad del toolchain obligan a concretarlo:

1. Los módulos de JUCE son librerías `INTERFACE`: sus `.cpp` se compilan *dentro* de nuestros
   targets. `/WX` a nivel de target convierte en error cualquier warning del propio JUCE.
2. MSVC tiene AddressSanitizer pero no UndefinedBehaviorSanitizer.
3. Dos versiones de clang-format formatean distinto, y la imagen de CI cambia de versión sin aviso.

### Decisión
- `/W4 /WX` **por archivo** sobre nuestras fuentes (`mv_strict_warnings` en `CMakeLists.txt`), con
  las cabeceras incluidas entre `<>` tratadas como externas. JUCE conserva sus flags recomendados.
- Job de CI con `-DMV_ASAN=ON` en Debug. El comportamiento indefinido lo vigilan `/W4` y
  clang-tidy; no hay UBSan.
- clang-format 19.1.1 y clang-tidy 23.1.7 fijados desde PyPI en la CI (el STL de Visual Studio 18
  exige Clang 22 o posterior para analizarlo). clang-tidy se ejecuta sólo
  sobre `src/`: las señales de los tests son literales a propósito.
- La suite del plugin compila las mismas fuentes que el plugin en un ejecutable propio, en vez de
  enlazar la librería que genera `juce_add_plugin`.
- Excepción aceptada a §4.1 ("cero locks"): sin IPP, `juce::dsp::FFT` toma un `SpinLock` propio
  de cada objeto FFT en cada transformada. Cada `StftEngine` tiene su FFT y sólo lo usa el hilo de
  audio, así que el lock nunca está disputado: cuesta una instrucción atómica, no una espera.

### Consecuencias
**Positivas:** cualquier warning nuevo en nuestro código rompe la CI, sin depender de JUCE; el
formato es reproducible; el `processBlock` real se audita con la trampa de asignaciones.

**Negativas:** sin UBSan, un desbordamiento con signo o un desplazamiento inválido no se detecta en
ejecución. La suite del plugin compila JUCE una vez más, unos minutos de CI.

### Alternativas consideradas
1. **clang-cl con ASan + UBSan.** Rechazada por ahora: duplica la matriz de compiladores para un
   proyecto que sólo se compila con MSVC.
2. **Separar nuestras fuentes en un target sin módulos de JUCE.** Rechazada: JUCE no ofrece una
   forma soportada de compilar los módulos una vez y enlazarlos como librería normal.

---

## ADR-009: Troceado, plazos y puente del Modo Identidad

### Contexto
ADR-007 fija la frontera (proceso Python, memoria compartida, el audio nunca espera). Quedaban por
decidir los detalles que convierten esa frontera en audio continuo: cómo se trocea, cuándo vence
un chunk, cómo se cose y cómo se arranca y vigila el proceso.

### Decisión
- **Geometría** (`ChunkLayout`, en tramas de 10 ms): el chunk k cubre la entrada `[kC, (k+1)C)`;
  el modelo recibe además `context` de audio previo y devuelve `C + X` muestras, las X primeras
  solapadas con la cola del chunk anterior. **Latencia del modo = C + X + D**, donde D es el plazo
  de inferencia. Es fija y se declara al host.
- **Entrada**: anillo indexado por posición absoluta, escrito por el audio y publicado con un
  atómico. El trabajador lee la ventana que quiere y comprueba después que no se la pisaron.
- **Salida**: 4 ranuras indexadas por número de chunk con marca de secuencia antes y después de
  copiar. Cuando a un chunk le toca sonar y su ranura no tiene su número, suena el seco y se cuenta
  como perdido. Lo tardío nunca se mira: no hay cola.
- **Costura**: medio Hann de X muestras entre la cola del chunk anterior y la cabeza del nuevo, o
  con el seco si alguno falta.
- **Trabajador**: si va tarde, salta al último chunk completo. Sube la resolución del temporizador
  de Windows a 1 ms mientras corre: con la de por defecto (15.6 ms) cada chunk llegaría tarde.
- **Proceso hijo**: `DOBLE_INFER_DIR` o la carpeta `doble-infer/` del repo, con su `.venv`. Sin
  tuberías; latido en la memoria compartida; se reinicia con espera creciente si muere o deja de
  latir 3 s (30 s de gracia al arrancar).
- **Modos**: los dos caminos se procesan siempre y se cruzan en 50 ms. El proceso de inferencia
  sólo se lanza la primera vez que se pide el Modo Identidad, que es el modo por defecto.
- **Voces**: `%APPDATA%/Doble/voces/*.onnx`; el estado guarda el nombre del archivo, no la ruta.

### Consecuencias
**Positivas:** la latencia es una constante conocida y verificable por test; un proceso colgado o
ausente sólo convierte la salida en seco; los tests de costuras, plazos y atascos corren sin GPU.

**Negativas:** el plazo D se paga siempre, aunque la inferencia llegue antes. Procesar los dos
modos a la vez cuesta la STFT del Modo Cuerpo también en Identidad (poco, frente a la GPU).

### Alternativas consideradas
1. **Latencia variable (reproducir en cuanto llega).** Rechazada: cada cambio de latencia es un
   salto audible y el host no puede compensarla.
2. **SOLA (búsqueda de la mejor alineación en la costura), como el modo en tiempo real de RVC.**
   Aplazada: el sintetizador recibe contexto y produce cabezas coherentes con la cola anterior; si
   la escucha encuentra costuras con fase rota, se añade en el trabajador sin tocar el audio.

### Enmienda 2026-12-20 — cuatro holguras del puente, cerradas
- **Las muestras compartidas son atómicas.** El anillo de entrada y las ranuras de salida son
  seqlocks: un lado puede leer una muestra mientras el otro la reescribe, y la marca posterior dice
  si la copia vale. Esa lectura a medias era una carrera de datos, comportamiento indefinido en C++
  aunque luego se descartara. Ahora cada muestra es un `std::atomic<float>` con orden relajado y
  las vallas ordenan las muestras respecto a la marca (Boehm, 2012); el audio pone además una valla
  de liberación al empezar cada bloque, para que quien lea una muestra nueva vea la posición
  publicada antes. En x86-64 los accesos relajados son las mismas instrucciones.
- **El plazo del trabajador es el tiempo real que queda.** Antes daba a cada conversión el plazo
  contado desde la posición publicada, más un bloque de holgura: hasta dos bloques de más, que el
  trabajador pasaba esperando una respuesta que ya no podía sonar mientras el chunk siguiente
  esperaba. Ahora ancla el reloj de la entrada cuando ve una posición recién publicada (en sus
  sondeos de 1 ms) y estima desde ahí dónde está el micrófono, también tras una conversión larga.
- **El latido lleva la generación del lanzamiento** (contrato v2). Muerto el lanzador del venv, el
  intérprete viejo vive unos 6 ms y podía latir sobre la región ya limpia: ese latido pasaba por el
  arranque del nuevo, lo daba por servido con el plazo de cuelgue de 3 s en vez del de arranque de
  30 s, y un nuevo que tardara en importar ONNX Runtime podía morir por "colgado". C++ sube la
  generación antes de cada lanzamiento, doble-infer la lleva en los 32 bits altos de cada latido y
  no cuenta nada de lo que publique otra.
- **Parar el puente no retiene el lock del estado.** `prepareToPlay` paraba el proceso (hasta
  segundos) con el lock que el temporizador y la UI toman en cada vuelta: si el host prepara desde
  otro hilo, la ventana se congelaba mientras tanto. Ahora el ciclo de vida del puente va con un
  lock propio, que el temporizador sólo intenta, y la UI sólo toma el del estado. Lo que no
  arregla: en el standalone y en los hosts que preparan desde el hilo de mensajes, parar el
  proceso ocupa ese hilo lo que tarde en cerrarse (lo normal, los 300 ms de cortesía; como mucho,
  unos 8 s si se cuelga), igual que un cambio de chunk. Quitarlo pide parar el proceso en segundo
  plano y que el puente acepte un arranque mientras aún muere el anterior: un cambio del ciclo de
  vida entero, no de este lock, y no compensa para algo que pasa al cambiar de dispositivo.

---

## ADR-010: El Modo Cuerpo: envolvente, F0, tono y laboratorio

### Contexto
ADR-002 fija la cadena fuente–filtro y ADR-003 el tamaño de trama. M3, M4 y M5 dejaban abiertos los
detalles que sólo se deciden midiendo: el orden cepstral, cómo se estima F0 y cómo llega cada trama
a la pantalla.

### Decisión
- **Orden cepstral 60 por defecto, no 40** (FR-7). El suavizado cepstral es una convolución
  circular sobre el espectro par, así que la imagen de un formante al otro lado de 0 Hz tira de
  él hacia abajo. Medido con un tren de impulsos por un resonador (test oculto `[medida]`): con
  40, el pico de la envolvente cae un bin (47 Hz a N = 1024) por debajo de formantes de 500, 800
  y 1600 Hz; con 60, a menos de un bin para F0 de 100 a 250 Hz y formantes de 500 a 2500 Hz. 60 sigue por debajo
  de la quefrencia del armónico más agudo que se detecta (F0 = 500 Hz son 96 muestras a 48 kHz).
  El orden es un parámetro (`cepstralOrder`, 10 a 100) para el experimento del cuaderno.
- **F0 por el método de McLeod** (NSDF): autocorrelación por FFT normalizada por la energía de los
  dos tramos que compara, primer máximo que llega al 90 % del más alto y parábola para afinar.
  Trama propia que cubre dos periodos de 60 Hz (2048 muestras a 48 kHz) y un análisis cada media
  trama. No depende de la N de la STFT, y por debajo de una claridad de 0.35 devuelve 0.
- **Tono por desplazamiento de picos** (Laroche & Dolson): en cada trama se buscan los picos del
  residuo, y cada uno se lleva con su región (hasta medio camino de sus vecinos) al bin más cercano
  a su frecuencia real por la razón; la fracción que falta la pone el avance de fase. Con bloqueo,
  los bins de la región conservan respecto al pico la fase que tenían; sin él (el A/B de M4,
  parámetro `phaseLocking`), cada bin acumula la suya. Se redondea el desplazamiento, no el
  destino, para que el lóbulo quede a menos de medio bin de la frecuencia que marca la fase. Con
  razón exactamente 1 los bins no se tocan; al volver a 1, cada trama corrige la mitad de lo que
  la fase sintetizada se aparta de la de análisis hasta que queda a menos de 0.01 rad, para no
  cancelar a medias los parciales con las tramas que aún se solapan.
- **Formantes**: la envolvente de la trama se reescala con `SpectralEnvelope::warp` y multiplica
  al residuo ya desplazado. Tono y formantes se suavizan trama a trama durante el número entero
  de tramas que cubre 20 ms (4 con N = 1024, 2 con N = 2048).
- **Trama N = 1024 / 2048** (el conmutador de ADR-003): parámetro `fftSize`. Un cambio lo aplica
  el temporizador del controlador en el hilo de mensajes, con el procesado suspendido; el proceso
  de inferencia sigue en marcha porque la geometría del Modo Identidad no cambia.
- **Audio → UI por `SpectrumFifo`**: un `juce::AbstractFifo` de tres tramas (espectro, envolvente
  y envolvente desplazada, F0 y razón de tono), con la memoria reservada una vez para N = 2048.
  Si la UI no ha recogido, la trama se descarta. F1, F2 y F3 los busca la UI sobre la envolvente,
  fuera del hilo de audio.

### Consecuencias
**Positivas:** la envolvente que se dibuja es la que procesa el motor (ADR-002); el análisis corre
también en Modo Identidad, así que el F0 detectado sirve para acercar el tono previo (FR-42).

**Negativas:** a N = 1024 dos formantes vecinas se empujan hasta unos 100 Hz (700, 1800 y
2900 Hz), y a 500 Hz de distancia se funden en un pico (700 y 1200 Hz dan uno en 844); los
marcadores son aproximados, como dice FR-26. La envolvente de orden 60 alisa sobre unos 800 Hz: lo que no
alcanza de un formante agudo se queda en el residuo y no se mueve con las formantes. Con
N = 1024 apenas se nota; con N = 2048, que resuelve mejor los armónicos, el pico del test 4 cae en
1125 Hz en vez de 1600 para F0 = 120 Hz, y en 1688 para F0 = 200 Hz (test oculto `[medida]`).

### Alternativas consideradas
1. **Envolvente verdadera (*true envelope*) o LPC.** Siguen mejor los picos, pero iteran o pueden
   volverse inestables al modificarlas (ADR-002). Quedan para el cuaderno.
2. **YIN para F0.** Precisión parecida; McLeod sale directo de la misma autocorrelación por FFT.
3. **Envolvente verdadera para el residuo.** Pasaría por los picos de los armónicos y dejaría el
   residuo plano, lo que arreglaría el formante a medias de N = 2048, a cambio de unas 20
   iteraciones de dos FFT por trama. Queda como mejora si la escucha lo pide (blueprint §8).
4. **Estirar el espectro bin a bin** (cada bin de salida lee el de entrada en j / razón), el
   phase vocoder de manual. Rechazada por medida: estira también el lóbulo de cada parcial, que
   es como acortar la ventana, y la salida late a la frecuencia de las tramas. Un seno de 220 Hz
   subido una octava medía 63 Hz en el detector, por el batido.

---

## ADR-011: El carácter: aliento y micro-variación

### Contexto
FR-15 pide aliento conformado por la envolvente, no ruido plano, y FR-16 una micro-variación del F0
por ruido de baja frecuencia de hasta ±2 %. ADR-002 ya dejaba el sitio (el ruido entra por el
residuo); quedaban por decidir el ruido, su nivel y su ritmo.

### Decisión
- **Aliento en el residuo, después del tono y antes de la envolvente desplazada**
  (`BreathNoise`): cada bin recibe ruido de magnitud 1 y fase al azar, salvo DC y Nyquist: un
  signo al azar por trama en DC sería un retumbo de continua que ningún susurro tiene. Sale
  conformado por la envolvente que va a sonar, así que el aliento se mueve con las formantes.
- **Mezcla de igual potencia**, √(1 − a) · voz + √a · ruido, con el ruido escalado para llevar
  bajo la envolvente la energía de la voz de esa trama: el volumen no cambia con el dial y una
  trama en silencio no tiene aliento. Al 100 % es un susurro.
- **Compensación del solape**: la voz de tramas que se solapan se suma en fase y el ruido de cada
  una, en potencia. Sin compensar, el susurro salía 5.9 dB más flojo que la voz con H = N/4 (la
  cuenta da 6.0); la amplitud del ruido se multiplica por √(N/H). Medido después: +0.09 dB.
- **Micro-variación como ruido de valores** (`PitchJitter`): un punto al azar en [−1, 1] cada
  125 ms (8 Hz) unido al siguiente por media onda de coseno, multiplicando la razón de tono de cada
  trama por 1 + profundidad · 2 % · valor. Está acotado por construcción, no tiene esquinas y el
  91 % de su energía cae por debajo de 4 Hz (medido sobre 2¹⁵ tramas).
- **Ruido propio y repetible** (`Xorshift32`): sin estado global ni llamadas al sistema; se
  vuelve a sembrar en `reset()`. Como el ruido se genera por trama, el test 6 sigue valiendo con
  aliento y micro-variación encendidos, y el test 2 con los dos en 0 (salen los bins intactos y la
  razón 1 exacta).
- Los dos diales se suavizan trama a trama en 20 ms (FR-18), como el tono y las formantes.

### Consecuencias
**Positivas:** el aliento y el susurro salen de la misma cadena fuente–filtro, sin un generador
aparte; los dos controles son deterministas y testeables sin escucharlos.

**Negativas:** el aliento sigue la envolvente media de la trama, no la forma real del ruido de la
glotis (más fuerte en agudos en una voz soplada de verdad). La cadencia de 8 Hz y el tope de 2 %
son puntos de partida para el oído, no medidas de una voz.

### Alternativas consideradas
1. **Ruido blanco en el tiempo, filtrado aparte.** Haría falta un filtro que copiara la envolvente
   trama a trama; en el residuo esa forma sale gratis (ADR-002).
2. **Mezcla lineal (1 − a) · voz + a · ruido.** Baja 3 dB a mitad del dial, porque voz y ruido no
   están correlados.
3. **Jitter ciclo a ciclo** (el *jitter* de la fonética, por periodo glotal). El tono se mueve por
   trama, cada 5.3 ms con N = 1024: no hay resolución para seguir periodos, y FR-16 pide baja
   frecuencia.

---

## ADR-012: Presets y medidor de carga

### Contexto
FR-29 y FR-30 piden presets JSON y cinco de fábrica que expliquen lo que hacen; FR-28 y §4.5, la
carga de `processBlock` frente a su presupuesto y los xruns. El estado del host (APVTS) ya guarda
todo; faltaba decidir qué es un preset y cómo se mide sin tocar el hilo de audio.

### Decisión
- **Un preset define la voz entera:** trae el valor de cada parámetro de la voz por su
  `parameterID`, y al cargarlo lo que no trae va a su valor por defecto. Así un preset viejo sigue
  cargando cuando aparecen parámetros nuevos (§3.6) y siempre suena igual, sea cual sea el estado
  de antes. Un ID que ya no existe se ignora, un valor fuera de rango se acota y uno que no es
  número se descarta.
- **Lo que no es de la voz nunca viaja**, ni al guardar ni al cargar: el pánico; el chunk, que
  reiniciaría el proceso de inferencia; la trama, que cambiaría la latencia declarada al host; el
  tono previo, que depende de tu voz y de cada modelo; y el volumen, que un preset no debe subir
  de golpe (§4.2).
- **Formato** `{ "version": 1, "name", "description", "parameters": { id: valor } }`; un archivo
  de otra versión o que no es un objeto no carga. Se aplican desde el hilo de mensajes con gesto,
  como un usuario, y el host los ve.
- **Los cinco de fábrica son del Modo Cuerpo** (lo dicen explícitamente: el modo por defecto es
  Identidad) y cada uno enseña una cosa: Gigante, Pequeño, Otro cuerpo (sólo el filtro), Ardilla
  (tono y formantes juntos, lo que se evita) y Susurro.
- **Medidor:** `processBlock` mide su propio tiempo con `steady_clock` (en MSVC,
  QueryPerformanceCounter: una lectura de contador sin bloqueo, la única excepción a «cero llamadas
  al sistema» de §4.1) y lo apunta en `LoadMeter`,
  que guarda con atómicos relajados el pico desde la última lectura de la UI (en fracción del
  presupuesto y en µs) y cuenta los bloques por encima del 100 %. La UI lo lee 10 veces por
  segundo: ve el peor bloque de cada décima, que es lo que avisa de un corte.
- **Sin registro a disco.** §4.5 preveía un FIFO de eventos que la UI escribiera; §4.3 prohíbe
  escribir nada sin pulsar "grabar". Ganó la privacidad: los eventos se quedan en indicadores
  atómicos visibles en la ventana.

### Consecuencias
**Positivas:** presets y estado del host comparten contrato y prueba; el medidor no añade nada al
hilo de audio más que dos lecturas del reloj y tres atómicos.

**Negativas:** la UI no muestra el p99 del SLO sino el pico (más pesimista); el p99 lo mide el test
oculto `[perf]`. Un xrun aquí es un bloque que tardó más que su duración: los cortes que provoca
el driver por otras causas no los ve el plugin.

### Alternativas consideradas
1. **Presets parciales** (sólo lo que traen, el resto se queda). Más cómodo para combinar, pero un
   preset sonaría distinto según lo que hubiera antes.
2. **Histograma en el hilo de audio para el p99.** Posible sin asignar, pero añade estado y una
   lectura que no cambia ninguna decisión en vivo.
3. **Programas del host** (`getNumPrograms`). Los hosts los tratan de forma desigual y el
   standalone no los enseña; el selector propio funciona igual en los dos.
