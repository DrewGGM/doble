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

**Efecto del orden cepstral:** *(prueba 20, 40, 80 y describe qué cambia)*

---

## M4 — Tono: por qué aparece el efecto chipmunk

- Sube el tono +7 semitonos **sin** tocar formantes. Describe cómo suena.
- ¿Qué es la «phasiness» y en qué tipo de sonido se nota más?
- A/B con y sin bloqueo de fase por picos. ¿Cuánto mejora realmente?
- ¿Qué pasa con las consonantes oclusivas (p, t, k)? ¿Por qué?

**Observaciones:**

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

---

## M6 — Carácter

- ¿Cuánto aliento hace falta antes de que suene a estática en vez de a persona?
- ¿Qué pasa si inyectas ruido **plano** en vez de conformado por la envolvente?
  (Vale la pena probarlo mal a propósito una vez, para oír la diferencia.)
- ¿Cuánto jitter es «natural» y a partir de dónde suena a nervioso?

**Observaciones:**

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
| | | |
