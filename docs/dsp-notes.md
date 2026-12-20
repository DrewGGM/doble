# Cuaderno de acústica

> **Este archivo es un entregable, no un extra.**
>
> El Definition of Done del blueprint tiene una casilla obligatoria por tarea: *«anotado en
> `dsp-notes.md` qué hace acústicamente»*. Es lo que impide que el proyecto termine siendo «una
> herramienta que funciona pero no sé por qué».
>
> Métrica de éxito asociada: **poder explicar los 6 parámetros sin mirar apuntes, al final de
> M5** (de 0/6 a 6/6).

Escribe aquí en cuanto observes algo, aunque sea desordenado. El orden se arregla en M7.

---

## N0 — El spike neuronal

Medido el 2026-12-20 en la RTX 5060 Laptop (driver 621.24), con la GPU compartida con otros
procesos. Comandos: `python tools/n0-spike/check_gpu.py` y, en `doble-infer/`,
`uv run python -m doble_infer.bench --wav voz.wav`.

| Dato | Valor |
|---|---|
| `onnxruntime-gpu` | 1.32.0 oficial de PyPI, CUDA 13, extras `[cuda,cudnn]` |
| Proveedor que ejecutó cada nodo (perfil) | `CUDAExecutionProvider` en ContentVec, RMVPE y la voz |
| GPU contra CPU, matmul 1024×1024 | 2.1 ms contra 8–9 ms (3.8–4.4×) |
| VRAM de los tres modelos cargados | ≈ 1.77 GB |
| Carga inicial / cambio de voz | 3.4 s / 0.7 s |
| fp16 | No compensa: RMVPE 21.9 → 20.6 ms, ContentVec 8.4 → 7.6 ms |

Latencia de una inferencia a 48 kHz, fp32, salida = chunk + 10 ms, 1 s de contexto:

| Chunk | p50 | p95 | p99 |
|---|---|---|---|
| 40 ms | 54.0 ms | 75.7 ms | 88.7 ms |
| 80 ms | 53.4 ms | 61.8 ms | 62.9 ms |
| 100 ms | 74.9 ms | 85.4 ms | 87.2 ms |
| 150 ms | 73.9 ms | 84.2 ms | 87.2 ms |
| 200 ms | 54.0 ms | 62.8 ms | 65.0 ms |

Por etapas: remuestreo ≈ 1 ms, ContentVec ≈ 9 ms, RMVPE ≈ 24 ms (2–4 ms son el mel en numpy),
sintetizador ≈ 21 ms. El coste apenas depende del chunk: domina el trabajo sobre el contexto, no
sobre el trozo nuevo. Con 0.5 s de contexto la mediana baja a 52–58 ms; con 2 s sube a 65–75 ms.
Con la GPU cargada al 30–75 % por otro proceso, el primer barrido dio 230–340 ms.

Render offline (eSpeak, chunks de 100 ms, modelo base preentrenado, que no es una voz de
personaje): sin NaN, nivel de salida 0.100 frente a 0.087 de entrada, correlación de energía por
trama 0.78, desviación mediana de tono −8 cents, 91 % de tramas a menos de 50 cents.

**Pendiente de verificación manual:** oírlo (N0.3) y juzgar si el retardo deja conversar
(puerta b). Eso no lo decide un script.

---

## N4 — Latencia y afinado

**Optimizaciones de ONNX Runtime (2026-12-20).** Medido a la cadencia real —una conversión por
periodo de chunk, no seguidas—, ventana = contexto + chunk + 20 ms, voz real:

| Chunk / contexto | Antes p50 / p95 / p99 | Con grafos CUDA + IO binding + caché de F0 |
|---|---|---|
| 80 ms / 0.5 s | 70.7 / 90.8 / 103.9 ms | 19.9 / 24.9 / 27.4 ms |
| 80 ms / 1.0 s | 75.0 / 95.6 / 105.1 ms | 20.9 / 24.9 / 25.7 ms |
| 100 ms / 0.5 s | 84.2 / 131.8 / 157.1 ms | 20.4 / 23.8 / 25.4 ms |
| 100 ms / 1.0 s | 57.8 / 78.4 / 84.8 ms | 21.1 / 25.6 / 26.4 ms |

Las tres redes estaban limitadas por el lanzamiento de kernels desde la CPU, no por el cálculo:
capturar cada una en un grafo CUDA con buffers fijos (IO binding) bajó ContentVec de 8.7 a 3.3 ms,
RMVPE de 29.5 a 9.3 ms y la voz de ~20 a 5.2 ms. RMVPE sólo recalcula la cola nueva (32 tramas)
con una caché de F0 por trama absoluta de 10 ms. Con otra carga ocupando el 98 % de la GPU, p99 de
61.8 ms. fp16 ahorraría otros ~4 ms pero queda apagado hasta oír su efecto (blueprint, §8). VRAM: 1813 MiB en la sesión en vivo, con
los grafos capturados en el hilo que sirve.

**Sesión en vivo** (`mv_tests "[live]"`: el hilo de audio simulado a tiempo real, bloques de 256 a
48 kHz, contra el `doble-infer` real en la RTX 5060, 1 s de contexto, costura de 20 ms):

| Chunk | Plazo | Latencia algorítmica | Duración | Chunks | Perdidos |
|---|---|---|---|---|---|
| 40 ms | 40 ms | 100 ms | 60 s | 1498 | 5 (0.33 %) |
| 60 ms | 40 ms | 120 ms | 60 s | 999 | 4 (0.40 %) |
| 80 ms | 30 ms | 130 ms | 60 s | 749 | 3 (0.40 %) |
| 80 ms | 40 ms | **140 ms** | **300 s** | 3749 | **3 (0.08 %)** |
| 80 ms | 40 ms | 140 ms | 120 s, build final | 1499 | 0 |
| 100 ms | 40 ms | 160 ms | 60 s | 599 | 3 (0.50 %) |

En la sesión con el build final, la inferencia que publica `doble-infer` fue de 21.0 ms y la
ida y vuelta medida por el trabajador de 21.2 ms: la memoria compartida no añade coste visible.

Los 0–5 perdidos de cada sesión son los primeros chunks, antes de que el trabajador se enganche
al ritmo: en régimen no se pierde ninguno. Queda por defecto **chunk 80 + costura 20 + plazo
40 = 140 ms** de latencia algorítmica, dentro del objetivo de 150 ms del PRD; a eso se suma la E/S
del driver y del cable virtual, que sólo mide el bucle de `routing-windows.md`.

**Pendiente de verificación manual:** qué chunk suena bien con tu voz (los de 40 y 60 ms entran
en tiempo real, pero los artefactos sólo los juzga el oído) y una sesión real en Discord de al
menos 5 minutos sin cortes.

---

## M0 — La medición que decide el proyecto

*Rellenar tras seguir [`routing-windows.md`](routing-windows.md).*

| Dato | Valor |
|---|---|
| Fecha | |
| Micrófono | |
| API de audio | |
| Sample rate | |
| Buffer del driver | |
| Latencia reportada por el driver | |
| **Latencia real medida** | |
| Cable virtual | |
| ¿Pasa la puerta de 35 ms? | |

**Qué aprendí:**

---

## M2 — STFT: la reconstrucción perfecta

Preguntas que este milestone debería dejarte responder:

- ¿Por qué el solape del 75 % permite reconstruir la señal y el 50 % lo hace peor?
- ¿Qué es exactamente la condición COLA y por qué la ventana Hann la cumple?
- ¿Por qué hay que ventanear también en la síntesis, no sólo en el análisis?
- Si la señal sale amplificada exactamente 1.5x, ¿de dónde viene ese número?
- ¿Cuánta latencia añade N = 1024 a 48 kHz, y por qué es exactamente N y no N/2?

**Observaciones:**

*Medido por los tests (2026-12-20), para contrastar con lo que oigas:* la reconstrucción con Hann
periódica y salto N/4 queda por debajo de −60 dBFS con N = 1024 y con N = 2048; un impulso sale
exactamente N muestras después; y trocear la entrada en bloques de 1 a 4096 muestras no cambia la
salida en más de 1e−5. La normalización que hace falta es 1 / Σ w² = 1 / 1.5.

**Capturas:** *(antes / después)*

---

## M3 — La envolvente: aquí empiezas a ver la voz

Éste es el milestone más revelador del proyecto. Experimentos concretos:

1. Di **«aaaa»** sostenida y anota dónde caen F1 y F2.
2. Di **«iiii»** sostenida y anótalo otra vez. Compara.
3. Di **«uuuu»**. ¿Qué formante se movió más?
4. Susurra. ¿Qué le pasa al peine de armónicos? ¿Y a la envolvente?
5. Sube y baja el tono cantando la misma vocal. ¿Se mueven las formantes?

| Vocal | F1 (Hz) | F2 (Hz) | F3 (Hz) |
|---|---|---|---|
| a | | | |
| e | | | |
| i | | | |
| o | | | |
| u | | | |

> El punto 5 es el experimento clave del proyecto entero: si cantas la misma vocal a distintos
> tonos, **las formantes no se mueven** — sólo cambia el espaciado del peine. Eso es la
> independencia entre fuente y filtro, observada en tu propia voz. Cuando lo veas en pantalla,
> anótalo aquí con tus palabras.

**Observaciones:**

*Medido por los tests (2026-12-20), para contrastar con lo que veas:* con un tren de impulsos por
un resonador, el pico de la envolvente cae a menos de un bin (47 Hz a N = 1024) del formante. Con
orden 40 caía un bin por debajo en formantes de 500 a 1600 Hz: el suavizado cepstral trata el
espectro como si siguiera por debajo de 0 Hz en espejo, y la imagen del formante tira de él. Por
eso el orden por defecto es 60 (ADR-010). Con tres formantes a 700, 1800 y 2900 Hz, los
marcadores caen a menos de 100 Hz de cada una. El detector de F0 mide un seno de 65 a 490 Hz a
menos del 0.5 % y no se va a la octava con una voz de formante en 800 Hz.

Con N = 1024 y orden 60 la envolvente funde dos formantes a 500 Hz la una de la otra (700 y
1200 Hz dan un primer pico en 844): lo verás en la «a».

**Efecto del orden cepstral:** *(prueba 20, 40, 80 y describe qué cambia)*

---

## M4 — Tono: por qué aparece el efecto chipmunk

- Sube el tono +7 semitonos **sin** tocar formantes. Describe cómo suena.
- ¿Qué es la «phasiness» y en qué tipo de sonido se nota más?
- A/B con y sin bloqueo de fase por picos. ¿Cuánto mejora realmente?
- ¿Qué pasa con las consonantes oclusivas (p, t, k)? ¿Por qué?

**Observaciones:**

*Medido por los tests (2026-12-20):* la primera versión estiraba el espectro bin a bin, como el
phase vocoder de los libros, y un seno de 220 Hz subido una octava salía latiendo a la frecuencia
de las tramas: el detector medía 63 Hz. Estirar el espectro estira el lóbulo de la ventana, que es
como acortarla. Llevar cada pico con su región a su sitio nuevo lo quita: el seno desplazado sale
con más del 98 % de su energía a ±30 Hz de su frecuencia. Sin bloqueo de fase la energía cae en su
sitio, pero alguna trama late tanto que el detector mide la octava de abajo: eso es la phasiness.
Con una voz de formantes en 900 y 2200 Hz, el tono ×0.75 o ×1.5 deja los armónicos nuevos sobre la
envolvente original (desviación típica de menos de 5 dB), no sobre la desplazada.

---

## M5 — Formantes independientes: la tesis

El momento de la verdad. Con `pitchShift` a −5 st:

| Configuración | Cómo suena |
|---|---|
| `formantShift` = 0 (se mueven juntos) | |
| `formantShift` = +5 (compensa el tono) | |
| `formantShift` = −5 (exagera) | |

- ¿Cuál es la combinación que suena más *creíble*, no la más extrema?
- ¿Por qué mover las formantes hacia arriba hace que la voz suene «más pequeña»?
- Prueba N = 1024 contra N = 2048 con tu voz grave. **¿Cuál se queda como valor por defecto?**
  (Esta decisión cierra ADR-003.)

**Observaciones:**

*Medido por los tests (2026-12-20), para decidir con datos además de con el oído:* el test 4 pasa
con N = 1024 y con N = 2048 (voz de 150 Hz, formante de 800 Hz subido una octava: pico en 1641 Hz
con las dos). Pero con N = 2048 y F0 = 120 Hz el pico cae en 1125 Hz, y con F0 = 200 Hz en 1688
(las cifras salen del test oculto `[medida]`). La
envolvente de orden 60 alisa sobre unos 800 Hz y no llega a la punta de un formante agudo; esa
punta se queda en el residuo, y el residuo no se mueve con las formantes. Con N = 2048 los
armónicos se resuelven mejor y esa punta pesa más. Es decir: 2048 separa mejor los armónicos de
una voz grave (bueno para el tono) y mueve las formantes de forma menos completa (malo para la
tesis). Un bloque de 512 muestras cuesta en el p99 de 571 a 667 µs con N = 1024 y de 578 a
922 µs con N = 2048 (test oculto `[perf]`, en esta máquina compartida): del 5 al 9 % del
presupuesto.

---

## M6 — Carácter

- ¿Cuánto aliento hace falta antes de que suene a estática en vez de a persona?
- ¿Qué pasa si inyectas ruido **plano** en vez de conformado por la envolvente?
  (Vale la pena probarlo mal a propósito una vez, para oír la diferencia.)
- ¿Cuánto jitter es «natural» y a partir de dónde suena a nervioso?

**Observaciones:**

*Medido por los tests (2026-12-20), para contrastar con lo que oigas:* con el aliento al 100 %, una
voz de 150 Hz deja de tener F0 para el detector en más del 90 % de las tramas, pero conserva el
nivel (+0.09 dB) y el reparto entre graves y agudos (energía de 4–8 kHz frente a 0.3–2 kHz: −52.5
dB contra −53.0 de la voz); un ruido plano tendría ahí decenas de dB más. Entre medias, el detector
encuentra el F0 en el 100, 89, 70 y 17 % de las tramas con el 10, 30, 50 y 70 % de aliento: la voz
se va volviendo susurro poco a poco. La micro-variación al 100 % pasea un seno de 220 Hz entre
215.8 y 224.2 Hz (±1.9 %), y en 0 lo deja clavado. El aliento no toca DC ni Nyquist: un signo al
azar por trama en DC era un retumbo de continua por debajo de 50 Hz que un susurro no tiene.

---

## Los 6 parámetros, explicados con mis palabras

*Rellenar al terminar M5. Ésta es la métrica de éxito: 6/6 sin mirar apuntes.*

| Parámetro | Qué hace acústicamente | Qué le pasa a mi aparato fonador |
|---|---|---|
| `pitchShift` | | |
| `formantShift` | | |
| `breath` | | |
| `jitter` | | |
| `dryWet` | | |
| `outputGain` | | |

---

## Cosas que salieron mal y qué aprendí

*El registro más valioso del cuaderno. Anota cada bug de DSP que te costó más de una hora — con
la causa raíz, no sólo el síntoma.*

| Síntoma | Causa raíz | Cómo lo encontré |
|---|---|---|
| El susurro (aliento al 100 %) salía 5.9 dB más flojo que la voz, aunque cada trama llevaba la misma energía | En el overlap-add la voz de las cuatro tramas que se solapan se suma en fase y el ruido de fase al azar de cada una, en potencia: pierde un factor N/H = 4 (−6 dB). Se compensa con √(N/H) en la amplitud del ruido (ADR-011) | El test de nivel del susurro, comparando el RMS de la salida con aliento y sin él |
| | | |
