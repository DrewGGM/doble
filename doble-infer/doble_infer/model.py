"""Conversion de voz RVC v2 sobre tres modelos ONNX.

    ventana (tasa del host) ── remuestreo ──▶ 16 kHz
        ├─ ContentVec ─▶ que se dice   (768 rasgos cada 20 ms, duplicados a 10 ms)
        └─ RMVPE ──────▶ con que tono  (F0 cada 10 ms, desplazado FR-42)
    sintetizador de la voz ─▶ solo las ultimas tramas ─▶ tasa del host

La ventana trae contexto a la izquierda porque el modelo necesita oir lo que
vino antes para no cortar palabras (N2.2). Pero solo se sintetiza la cola: el
coste del decodificador escala con el trozo nuevo, no con el contexto.
"""

import copy
import time
from pathlib import Path

import numpy as np

from doble_infer import features as fx
from doble_infer.sesiones import cerrar_perfil, crear_sesion, nombres, proveedores_por_defecto

CONTENTVEC = "contentvec.onnx"
RMVPE = "rmvpe.onnx"
SALTO_CONTENTVEC = 320      # ContentVec da un vector cada 20 ms a 16 kHz
CAMPO_CONTENTVEC = 400      # y cada vector mira 25 ms de audio
# Tramas extra que se sintetizan delante de la cola pedida y luego se tiran:
# el decodificador ve ceros a su izquierda. Medido contra el modelo sin
# recortar: la primera trama se aparta un 60 % del pico, la 2.ª a 4.ª un
# 1-2 % y a partir de la 5.ª coincide (< 1e-4).
MARGEN_TRAMAS = 4
TRAMAS_POR_SEGUNDO = 100


class _Reloj:
    """Tiempo de cada etapa de la ultima conversion, en milisegundos."""

    def __init__(self):
        self.tramos: dict[str, float] = {}
        self._ultimo = time.perf_counter()

    def marca(self, etapa: str) -> None:
        ahora = time.perf_counter()
        self.tramos[etapa] = self.tramos.get(etapa, 0.0) + (ahora - self._ultimo) * 1000
        self._ultimo = ahora


class VoiceConverter:
    """Convierte ventanas de audio con la voz de un modelo RVC v2 en ONNX."""

    def __init__(self, models_dir: Path, voice_path: Path, host_rate: int,
                 providers: list[str] | None = None):
        if host_rate % TRAMAS_POR_SEGUNDO:
            raise ValueError("la tasa del host tiene que ser multiplo de 100 Hz")
        self._pedidos = providers or proveedores_por_defecto()
        self.host_rate = host_rate
        self._contentvec = crear_sesion(Path(models_dir) / CONTENTVEC, self._pedidos)
        self._rmvpe = crear_sesion(Path(models_dir) / RMVPE, self._pedidos)
        self._filtros = fx.filtros_mel()
        self.tiempos_ms: dict[str, float] = {}
        self._abrir_voz(Path(voice_path))
        self.convert(np.zeros(self.host_rate, np.float32), self.host_rate // 10)
        self.proveedores = {"contentvec": cerrar_perfil(self._contentvec),
                            "rmvpe": cerrar_perfil(self._rmvpe),
                            "voz": cerrar_perfil(self._voz)}

    def _abrir_voz(self, voice_path: Path) -> None:
        self._voz = crear_sesion(voice_path, self._pedidos)
        self.model_rate = int(self._voz.get_modelmeta().custom_metadata_map["sample_rate"])

    def con_voz(self, voice_path: Path) -> "VoiceConverter":
        """Otro conversor con la misma ContentVec y el mismo RMVPE y otra voz.
        Se prepara aparte mientras este sigue sirviendo (FR-39): las sesiones
        de ONNX Runtime admiten llamadas desde varios hilos."""
        otro = copy.copy(self)
        otro.tiempos_ms = {}
        otro._abrir_voz(Path(voice_path))
        otro.convert(np.zeros(self.host_rate, np.float32), self.host_rate // 10)
        otro.proveedores = {**self.proveedores, "voz": cerrar_perfil(otro._voz)}
        return otro

    @property
    def paso(self) -> int:
        """Muestras del host por trama de 10 ms."""
        return self.host_rate // TRAMAS_POR_SEGUNDO

    def usa_gpu(self) -> bool:
        return all(p == "CUDAExecutionProvider" for p in self.proveedores.values())

    def convert(self, window: np.ndarray, out_len: int,
                pitch_semitones: float = 0.0) -> np.ndarray:
        """Devuelve exactamente out_len muestras: la conversion de las
        ULTIMAS out_len muestras de window. Ambas longitudes, multiplos de
        host_rate / 100."""
        if len(window) % self.paso or out_len % self.paso or not 0 < out_len <= len(window):
            raise ValueError("ventana y salida tienen que ser multiplos de 10 ms")
        reloj = _Reloj()
        audio = fx.remuestrear(np.asarray(window, np.float32), self.host_rate, fx.TASA_MODELOS)
        reloj.marca("remuestreo")
        tramas = len(audio) // fx.SALTO_F0
        rasgos = self._contenido(audio, tramas)
        reloj.marca("contentvec")
        f0 = fx.desplazar_f0(self._f0(audio)[:tramas], pitch_semitones)
        reloj.marca("rmvpe")
        cola = min(out_len // self.paso + MARGEN_TRAMAS, tramas)
        voz = self._sintetizar(rasgos, f0, cola)
        reloj.marca("voz")
        salida = fx.remuestrear(voz, self.model_rate, self.host_rate)[-out_len:]
        reloj.marca("remuestreo")
        self.tiempos_ms = reloj.tramos
        return salida

    def _contenido(self, audio: np.ndarray, tramas: int) -> np.ndarray:
        """Rasgos de ContentVec a 10 ms. El relleno por reflexion de la
        derecha hace que la ultima trama cubra el final de la ventana en vez
        de quedarse 15 ms corta."""
        relleno = CAMPO_CONTENTVEC - SALTO_CONTENTVEC // 2
        x = np.pad(audio, (0, relleno), mode="reflect")[None, :]
        (entrada,), salida = nombres(self._contentvec)
        rasgos = self._contentvec.run([salida], {entrada: x})[0]
        rasgos = np.repeat(rasgos, 2, axis=1)[:, :tramas]
        if rasgos.shape[1] < tramas:
            raise RuntimeError("ContentVec devolvio menos tramas de las esperadas")
        return np.ascontiguousarray(rasgos, dtype=np.float32)

    def _f0(self, audio: np.ndarray) -> np.ndarray:
        mel = fx.log_mel(audio, self._filtros)
        tramas = mel.shape[1]
        (entrada,), salida = nombres(self._rmvpe)
        x = fx.rellenar_tramas_rmvpe(mel)[None, :, :]
        saliencia = self._rmvpe.run([salida], {entrada: x})[0][0, :tramas]
        return fx.decodificar_f0(saliencia)

    def _sintetizar(self, rasgos: np.ndarray, f0: np.ndarray, cola: int) -> np.ndarray:
        entradas, salida = nombres(self._voz)
        feed = {
            "phone": rasgos,
            "pitch": fx.f0_a_coarse(f0)[None, :],
            "pitchf": f0[None, :],
            "sid": np.zeros(1, np.int64),
            "frames": np.array([cola], np.int64),
        }
        return self._voz.run([salida], {k: feed[k] for k in entradas})[0].reshape(-1)
