# Ruteo de audio en Windows — y la medición que decide el proyecto

**Milestone M0.** Esto se hace **antes** de escribir una línea de DSP.

---

## Por qué esto va primero

Discord sólo deja elegir un micrófono; no acepta plugins. Para que te oigan modulado, la voz
procesada tiene que aparecer ante Windows como un dispositivo de entrada. Eso significa un cable
de audio virtual, y ese cable añade latencia que **no controlas desde tu código**.

El presupuesto total del proyecto es 35 ms. Si la cadena de ruteo se come 100 ms por sí sola, no
hay algoritmo que lo arregle: el proyecto cambia de forma. Por eso se mide primero.

> **Puerta M0.** Si no consigues ≤ 35 ms de ida y vuelta con un passthrough puro, **para y
> rediseña**. No sigas a M1.

---

## La cadena

```
Micrófono físico
      │
      ▼
Doble (standalone)                 ← tu app
      │
      ▼
Cable de audio virtual             ← VoiceMeeter o VB-CABLE
      │
      ▼
Discord / OBS / juego              ← configurado para escuchar el cable
```

## Opción A — VoiceMeeter Banana (recomendada)

VB-CABLE tiene problemas documentados de latencia (más de 100 ms) en Windows 11, por eso queda
como plan B pese a ser más simple.

1. Instalar [VoiceMeeter Banana](https://vb-audio.com/Voicemeeter/banana.htm). **Reiniciar**
   (instala un driver; sin reiniciar no aparecen los dispositivos).
2. En VoiceMeeter, `HARDWARE INPUT 1` → tu micrófono real. Preferir **WDM** o **KS** sobre MME.
3. En Doble (`Options → Audio/MIDI Settings`): entrada = tu micrófono, salida = `VoiceMeeter Input`.
4. En Discord: `Ajustes → Voz y vídeo → Dispositivo de entrada` = `VoiceMeeter Output`.
5. Desactivar en Discord: supresión de ruido, cancelación de eco y control automático de
   ganancia. Todos añaden latencia y procesan encima de lo tuyo.

## Opción B — VB-CABLE (plan B)

1. Instalar [VB-CABLE](https://vb-audio.com/Cable/). Reiniciar.
2. Doble: salida = `CABLE Input`.
3. Discord: entrada = `CABLE Output`.

## Opción C — ASIO4ALL (plan C, si la latencia no baja)

ASIO evita la pila de audio de Windows y suele bajar bastante la latencia. Contrapartida: ASIO
normalmente exige que entrada y salida sean **el mismo dispositivo**, lo que complica el ruteo a
un cable virtual. Probar sólo si A y B fallan.

---

## Cómo medir la latencia de verdad

No te fíes de la cifra que reporta el driver: sólo cuenta su propio buffer, no la cadena completa.

### Método del bucle grabado

1. Abrir Doble en **Modo Cuerpo** con todos los controles neutros. No es un passthrough puro: la
   STFT añade exactamente N = 1024 muestras (21.3 ms a 48 kHz, 23.2 ms a 44.1 kHz), una cifra
   exacta que verifica el test "StftEngine retrasa un impulso exactamente N muestras". Se resta de
   la medida para obtener la del ruteo.
2. Abrir Audacity (o Reaper) y preparar dos pistas.
3. Reproducir por los altavoces un **click seco** (un impulso, no un beep largo).
4. Grabar simultáneamente: la pista 1 desde el micrófono directo, la pista 2 desde la salida del
   cable virtual.
5. Ampliar hasta ver las dos ondas y medir la separación entre los dos clicks en **muestras**.
6. `latencia_ms = muestras / sample_rate * 1000`, y `ruteo_ms = latencia_ms − 21.3` (a 48 kHz).
7. Repetir en **Modo Identidad**: la UI muestra la latencia algorítmica exacta del modo (chunk +
   costura + plazo); lo que sobre es ruteo más driver.

### Qué anotar

Guarda esto en `docs/dsp-notes.md` — es el primer dato real del proyecto:

| Dato | Valor |
|---|---|
| Fecha de la medición | |
| Micrófono usado | |
| API de audio (WASAPI / ASIO / KS) | |
| Sample rate | |
| Tamaño de buffer del driver | |
| Latencia reportada por el driver | |
| **Latencia real medida (ida y vuelta)** | |
| Cable virtual usado | |
| ¿Pasa la puerta de 35 ms? | |

### Si no pasas la puerta

En orden, de más barato a más caro:

1. Bajar el tamaño de buffer del driver (256 → 128 → 64 muestras). Vigila los xruns.
2. Cambiar de MME a WASAPI, y de WASAPI compartido a exclusivo.
3. Probar VoiceMeeter si estabas en VB-CABLE, o al revés.
4. Probar ASIO4ALL.
5. Si nada baja de 35 ms: **replantear**. Opciones honestas — aceptar más latencia y renegociar la
   métrica del PRD, o cambiar el caso de uso (grabación en vez de conversación en vivo).

Lo que **no** hay que hacer es seguir a M1 esperando que se arregle solo. No se arregla.

---

## Presupuesto de latencia, para tener contexto

| Etapa | Coste típico |
|---|---|
| Buffer de entrada del driver | 3–6 ms |
| **STFT (N = 1024 a 48 kHz)** | **21.3 ms** |
| Buffer de salida del driver | 3–6 ms |
| Cable virtual | 2–10 ms (VoiceMeeter) · 20–100 ms (VB-CABLE en Win11) |
| **Total objetivo** | **≤ 35 ms** |

La STFT se lleva sola dos tercios del presupuesto, y no es negociable sin perder calidad
(ADR-003). De ahí que todo lo demás tenga que estar muy ajustado — y de ahí que esta medición sea
la que decide si el proyecto es viable.

Discord añade además entre 50 y 150 ms de red por su cuenta, pero eso afecta a quien te escucha,
no a la sensación de "hablar con retardo" que tendrías tú si te monitorizas.
