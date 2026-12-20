"""Procesado de senal previo y posterior al modelo, en numpy puro.

Reproduce lo que hace la canalizacion de RVC con torch y librosa, sin arrastrar
ninguna de las dos al proceso en vivo:

  · remuestreo polifasico exacto entre tasas enteras
  · log-mel de 128 bandas que espera RMVPE
  · decodificacion de la salida de RMVPE a F0 en Hz
  · F0 en Hz -> indice "coarse" 1..255 que espera el codificador de RVC
"""

from math import gcd

import numpy as np
from scipy.signal import resample_poly

TASA_MODELOS = 16000      # ContentVec y RMVPE trabajan a 16 kHz
SALTO_F0 = 160            # una trama de F0 cada 10 ms
N_FFT_MEL = 1024
BANDAS_MEL = 128
FMIN_MEL = 30.0
FMAX_MEL = 8000.0
SUELO_MEL = 1e-5
MULTIPLO_TRAMAS_RMVPE = 32
UMBRAL_RMVPE = 0.03

# Rango de F0 que RVC proyecta sobre los 255 indices de su embedding de tono.
F0_MIN = 50.0
F0_MAX = 1100.0


def remuestrear(x: np.ndarray, origen: int, destino: int) -> np.ndarray:
    """Remuestreo polifasico. Con tasas multiplo de 100 Hz, una entrada de
    k·origen/100 muestras sale con exactamente k·destino/100."""
    if origen == destino:
        return x.astype(np.float32, copy=False)
    comun = gcd(origen, destino)
    # padtype="line" extrapola los bordes en vez de rellenar con ceros: sin
    # esto las ultimas muestras de cada ventana salen atenuadas.
    y = resample_poly(x, destino // comun, origen // comun, padtype="line")
    return y.astype(np.float32, copy=False)


def _hz_a_mel(f):
    return 2595.0 * np.log10(1.0 + np.asarray(f, dtype=np.float64) / 700.0)


def _mel_a_hz(m):
    return 700.0 * (10.0 ** (np.asarray(m, dtype=np.float64) / 2595.0) - 1.0)


def filtros_mel() -> np.ndarray:
    """Banco de filtros triangulares (escala HTK, normalizacion de area
    "slaney"), igual que librosa.filters.mel(htk=True). Forma [128, 513]."""
    frecuencias_fft = np.linspace(0.0, TASA_MODELOS / 2, N_FFT_MEL // 2 + 1)
    mel_f = _mel_a_hz(np.linspace(_hz_a_mel(FMIN_MEL), _hz_a_mel(FMAX_MEL), BANDAS_MEL + 2))
    anchos = np.diff(mel_f)
    rampas = mel_f[:, None] - frecuencias_fft[None, :]
    subida = -rampas[:-2] / anchos[:-1, None]
    bajada = rampas[2:] / anchos[1:, None]
    pesos = np.maximum(0.0, np.minimum(subida, bajada))
    pesos *= (2.0 / (mel_f[2:] - mel_f[:-2]))[:, None]
    return pesos.astype(np.float32)


def log_mel(audio_16k: np.ndarray, filtros: np.ndarray, desde: int = 0) -> np.ndarray:
    """Log-mel centrado (relleno por reflexion, como torch.stft center=True).
    Devuelve [128, len // 160 + 1 - desde]: las tramas a partir de `desde`,
    identicas a las que saldrian calculando todas."""
    mitad = N_FFT_MEL // 2
    relleno = np.pad(audio_16k.astype(np.float32), (mitad, mitad), mode="reflect")
    ventanas = np.lib.stride_tricks.sliding_window_view(relleno, N_FFT_MEL)
    tramas = ventanas[desde * SALTO_F0::SALTO_F0]
    ventana = np.hanning(N_FFT_MEL + 1)[:-1].astype(np.float32)   # Hann periodica
    magnitud = np.abs(np.fft.rfft(tramas * ventana, axis=1)).astype(np.float32)
    return np.log(np.maximum(filtros @ magnitud.T, SUELO_MEL))


def rellenar_tramas_rmvpe(mel: np.ndarray) -> np.ndarray:
    """RMVPE es una U-Net: el eje temporal tiene que ser multiplo de 32."""
    tramas = mel.shape[1]
    total = MULTIPLO_TRAMAS_RMVPE * ((tramas - 1) // MULTIPLO_TRAMAS_RMVPE + 1)
    return np.pad(mel, ((0, 0), (0, total - tramas)))


_CENTS = np.pad(20.0 * np.arange(360) + 1997.3794084376191, (4, 4))


def decodificar_f0(saliencia: np.ndarray, umbral: float = UMBRAL_RMVPE) -> np.ndarray:
    """Media local ponderada de 9 bins alrededor del maximo de cada trama.
    Tramas con saliencia maxima <= umbral salen sin tono (0 Hz)."""
    centro = np.argmax(saliencia, axis=1)
    filas = np.arange(saliencia.shape[0])
    rellena = np.pad(saliencia, ((0, 0), (4, 4)))
    vecinos = np.lib.stride_tricks.sliding_window_view(rellena, 9, axis=1)[filas, centro]
    cents = np.lib.stride_tricks.sliding_window_view(_CENTS, 9)[centro]
    media = np.sum(vecinos * cents, axis=1) / np.maximum(np.sum(vecinos, axis=1), 1e-12)
    media[np.max(saliencia, axis=1) <= umbral] = 0.0
    f0 = 10.0 * 2.0 ** (media / 1200.0)
    f0[media == 0.0] = 0.0
    return f0.astype(np.float32)


def desplazar_f0(f0: np.ndarray, semitonos: float) -> np.ndarray:
    """Tono previo a la inferencia (FR-42). 0 Hz sigue siendo 0 Hz."""
    return (f0 * 2.0 ** (semitonos / 12.0)).astype(np.float32)


def f0_a_coarse(f0: np.ndarray) -> np.ndarray:
    """Proyecta F0 sobre la escala mel en 255 indices: 1 = sin tono."""
    mel_min = 1127.0 * np.log(1.0 + F0_MIN / 700.0)
    mel_max = 1127.0 * np.log(1.0 + F0_MAX / 700.0)
    mel = 1127.0 * np.log(1.0 + f0.astype(np.float64) / 700.0)
    sonoras = mel > 0
    mel[sonoras] = (mel[sonoras] - mel_min) * 254.0 / (mel_max - mel_min) + 1.0
    return np.clip(np.rint(mel), 1, 255).astype(np.int64)
