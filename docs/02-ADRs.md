# Registro de Decisiones de Arquitectura (ADR)

| ID | Título | Estado | Fecha |
|---|---|---|---|
| ADR-001 | C++ con JUCE 8 como framework | Aceptada · **enmendada 2026-09-04** | 2026-09-03 |
| ADR-002 | Phase vocoder STFT + envolvente cepstral como motor | Aceptada | 2026-09-03 |
| ADR-003 | N = 1024 / H = 256 como punto de latencia por defecto | Aceptada | 2026-09-03 |
| ADR-004 | APVTS + atómicos como única frontera UI ↔ audio | Aceptada | 2026-09-03 |
| ADR-005 | App standalone + cable virtual como ruta de entrega | Aceptada | 2026-09-03 |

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
