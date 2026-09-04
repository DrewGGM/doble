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
