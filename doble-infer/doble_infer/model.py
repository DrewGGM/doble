"""Conversion de voz RVC v2 sobre tres modelos ONNX.

    ventana (tasa del host) ── remuestreo ──▶ 16 kHz
        ├─ ContentVec ─▶ que se dice   (768 rasgos cada 20 ms, duplicados a 10 ms)
        └─ RMVPE ──────▶ con que tono  (F0 cada 10 ms, desplazado FR-42)
    sintetizador de la voz ─▶ solo las ultimas tramas ─▶ tasa del host

La ventana trae contexto a la izquierda porque el modelo necesita oir lo que
vino antes para no cortar palabras (N2.2). Pero solo se sintetiza la cola: el
coste del decodificador escala con el trozo nuevo, no con el contexto.

Dos modos:

  · Disposicion fija (window_len y out_len dados, lo que usa el proceso en
    vivo): formas estaticas, IO binding y, en CUDA, grafos capturados (ver
    fijo.py). Solo acepta ventanas de esa longitud.
  · Dinamico (sin disposicion): cualquier longitud, sesiones normales. Para
    el banco de pruebas y la CI.

En ambos, si la peticion trae su posicion absoluta (end_position), el F0 de
las tramas ya vistas sale de una cache y RMVPE solo se ejecuta sobre la cola.
"""

import copy
import threading
import time
from pathlib import Path

import numpy as np

from doble_infer import features as fx
from doble_infer.cache_f0 import CacheF0, tramas_cola_rmvpe
from doble_infer.fijo import EjecucionFija, fijar_voz, opciones_ejecucion
from doble_infer.sesiones import (
    CUDA,
    cerrar_perfil,
    crear_sesion,
    descartar,
    nombres,
    proveedores_por_defecto,
)

CONTENTVEC = "contentvec.onnx"
RMVPE = "rmvpe.onnx"
SALTO_CONTENTVEC = 320      # ContentVec da un vector cada 20 ms a 16 kHz
CAMPO_CONTENTVEC = 400      # y cada vector mira 25 ms de audio
RELLENO_CONTENTVEC = CAMPO_CONTENTVEC - SALTO_CONTENTVEC // 2
# Tramas extra que se sintetizan delante de la cola pedida y luego se tiran:
# el decodificador ve ceros a su izquierda. Medido contra el modelo sin
# recortar: la primera trama se aparta un 60 % del pico, la 2.ª a 4.ª un
# 1-2 % y a partir de la 5.ª coincide (< 1e-4).
MARGEN_TRAMAS = 4
TRAMAS_POR_SEGUNDO = 100
# Identificadores de grafo CUDA dentro de cada sesion: uno por forma.
GRAFO_TOTAL, GRAFO_COLA = 0, 1


class _Reloj:
    """Tiempo de cada etapa de la ultima conversion, en milisegundos."""

    def __init__(self):
        self.tramos: dict[str, float] = {}
        self._ultimo = time.perf_counter()

    def marca(self, etapa: str) -> None:
        ahora = time.perf_counter()
        self.tramos[etapa] = self.tramos.get(etapa, 0.0) + (ahora - self._ultimo) * 1000
        self._ultimo = ahora


def _resumen(error: Exception) -> str:
    return str(error).splitlines()[0][:160] if str(error) else type(error).__name__


class _Dinamica:
    """Misma interfaz que EjecucionFija sobre una sesion de formas libres."""

    def __init__(self, sesion):
        self._sesion = sesion
        self._salida = sesion.get_outputs()[0].name

    def __call__(self, feed: dict[str, np.ndarray]) -> np.ndarray:
        return self._sesion.run([self._salida], feed)[0]


class VoiceConverter:
    """Convierte ventanas de audio con la voz de un modelo RVC v2 en ONNX."""

    def __init__(self, models_dir: Path, voice_path: Path, host_rate: int,
                 providers: list[str] | None = None,
                 window_len: int | None = None, out_len: int | None = None,
                 grafo_cuda: bool = True):
        if host_rate % TRAMAS_POR_SEGUNDO:
            raise ValueError("la tasa del host tiene que ser multiplo de 100 Hz")
        self._pedidos = providers or proveedores_por_defecto()
        self.host_rate = host_rate
        self.disposicion = None
        if window_len is not None or out_len is not None:
            self._validar(window_len or 0, out_len or 0)
            self.disposicion = (window_len, out_len)
        self.grafo_cuda = grafo_cuda and self.disposicion is not None and CUDA in self._pedidos
        self._grafo_voz = self.grafo_cuda
        # Conversiones y capturas de grafo, de una en una: una captura no
        # tolera trabajo de otro hilo en la GPU. Lo comparten las copias que
        # hace con_voz.
        self._gpu = threading.Lock()
        self._rng = np.random.default_rng()
        self._filtros = fx.filtros_mel()
        self._cache_f0 = CacheF0()
        self.tiempos_ms: dict[str, float] = {}
        self._aviso_rasgos = self._aviso_voz = None
        try:
            self._construir(Path(models_dir), Path(voice_path))
        except Exception as error:
            if not self.grafo_cuda:
                raise
            for nombre in ("_contentvec", "_rmvpe", "_voz"):
                if (sesion := self.__dict__.pop(nombre, None)) is not None:
                    descartar(sesion)
            self.grafo_cuda = self._grafo_voz = False
            self._aviso_rasgos = f"sin grafo CUDA ({_resumen(error)})"
            self._construir(Path(models_dir), Path(voice_path))

    def _construir(self, models_dir: Path, voice_path: Path) -> None:
        dims_cv = None
        if self.disposicion:
            dims_cv = {"muestras": self._muestras_16k(self.disposicion[0]) + RELLENO_CONTENTVEC}
        # RMVPE se queda con el eje de tiempo libre: una sola sesion sirve la
        # ventana entera y la cola, cada una con su grafo.
        self._contentvec = crear_sesion(models_dir / CONTENTVEC, self._pedidos,
                                        dims_cv, self.grafo_cuda)
        self._rmvpe = crear_sesion(models_dir / RMVPE, self._pedidos, None, self.grafo_cuda)
        self._abrir_voz(voice_path)
        self._preparar_rasgos()
        self.proveedores = {"contentvec": cerrar_perfil(self._contentvec),
                            "rmvpe": cerrar_perfil(self._rmvpe),
                            "voz": cerrar_perfil(self._voz)}

    @property
    def aviso(self) -> str | None:
        """Lo que conviene contar en el estado: partes que van sin grafo."""
        return " · ".join(a for a in (self._aviso_rasgos, self._aviso_voz) if a) or None

    # ── preparacion ──────────────────────────────────────────────────────
    def _muestras_16k(self, muestras_host: int) -> int:
        return muestras_host // self.paso * fx.SALTO_F0

    def _id(self, grafo: int) -> int | None:
        return grafo if self.grafo_cuda else None

    def _preparar_rasgos(self) -> None:
        """ContentVec y RMVPE: ejecutores y una pasada de calentamiento. En
        disposicion fija, aqui se capturan sus grafos."""
        if not self.disposicion:
            self._ej_contentvec = _Dinamica(self._contentvec)
            self._ej_rmvpe = self._ej_rmvpe_cola = _Dinamica(self._rmvpe)
            self.convert(np.zeros(self.host_rate, np.float32), self.host_rate // 10)
            return
        ventana, salida = self.disposicion
        n16 = self._muestras_16k(ventana)
        tramas = n16 // fx.SALTO_F0
        (e_cv,), _ = nombres(self._contentvec)
        (e_rm,), _ = nombres(self._rmvpe)
        total = fx.rellenar_tramas_rmvpe(np.zeros((fx.BANDAS_MEL, tramas + 1), np.float32))
        self._ej_contentvec = EjecucionFija(
            self._contentvec, {e_cv: np.zeros((1, n16 + RELLENO_CONTENTVEC), np.float32)},
            self._id(GRAFO_TOTAL))
        self._ej_rmvpe = EjecucionFija(self._rmvpe, {e_rm: total[None]},
                                       self._id(GRAFO_TOTAL))
        self._ej_rmvpe_cola = None
        cola = tramas_cola_rmvpe(salida // self.paso)
        if cola < tramas:
            self._ej_rmvpe_cola = EjecucionFija(
                self._rmvpe, {e_rm: np.zeros((1, fx.BANDAS_MEL, cola), np.float32)},
                self._id(GRAFO_COLA))

    def _abrir_voz(self, voice_path: Path) -> None:
        """Abre la voz y la calienta sola: no toca ContentVec ni RMVPE, que
        pueden estar sirviendo en otro hilo (FR-39).

        Con disposicion fija se intenta, por este orden: grafo CUDA, formas
        fijas sin grafo y, si el modelo no se deja reescribir (un export que
        no es el nuestro), formas libres."""
        self._aviso_voz = None
        self._ruidos: dict[str, tuple[int, ...]] | None = None
        tramas, salida = TRAMAS_POR_SEGUNDO, self.paso
        if self.disposicion:
            tramas, salida = self.disposicion[0] // self.paso, self.disposicion[1]
            cola = self._tramas_sintesis(salida, tramas)
            try:
                modelo, ruidos, tasa = fijar_voz(voice_path, tramas, cola)
            except ValueError as error:
                self._aviso_voz = f"voz con formas libres ({_resumen(error)})"
            else:
                self.model_rate = tasa
                self._ruidos = ruidos
                try:
                    self._voz_fija(modelo, tramas, cola, self._grafo_voz)
                except Exception as error:
                    if not self._grafo_voz:
                        raise
                    self._aviso_voz = f"voz sin grafo CUDA ({_resumen(error)})"
                    self._voz_fija(modelo, tramas, cola, False)
                return
        sesion = crear_sesion(voice_path, self._pedidos)
        try:
            self.model_rate = int(sesion.get_modelmeta().custom_metadata_map["sample_rate"])
            ejecutor = _Dinamica(sesion)
            ejecutor(self._feed_voz(tramas, self._tramas_sintesis(salida, tramas)))
        except Exception:
            descartar(sesion)
            raise
        self._voz, self._ej_voz = sesion, ejecutor

    def _voz_fija(self, modelo: bytes, tramas: int, cola: int, grafo: bool) -> None:
        """Solo la captura toma el candado de la GPU (ver servidor.py)."""
        sesion = crear_sesion(modelo, self._pedidos, {"tramas": tramas}, grafo)
        try:
            ejecutor = EjecucionFija(sesion, self._feed_voz(tramas, cola),
                                     GRAFO_TOTAL if grafo else None)
        except Exception:
            descartar(sesion)
            raise
        self._voz, self._ej_voz = sesion, ejecutor

    def _feed_voz(self, tramas: int, cola: int, rasgos=None, f0=None) -> dict[str, np.ndarray]:
        if rasgos is None:
            rasgos = np.zeros((1, tramas, 768), np.float32)
            f0 = np.zeros(tramas, np.float32)
        feed = {
            "phone": rasgos,
            "pitch": fx.f0_a_coarse(f0)[None, :],
            "pitchf": f0[None, :],
            "sid": np.zeros(1, np.int64),
        }
        if self._ruidos is None:
            feed["frames"] = np.array([cola], np.int64)
        else:
            # El ruido de la voz, nuevo en cada llamada: un grafo reproducido
            # repetiria el del momento de la captura.
            for nombre, forma in self._ruidos.items():
                feed[nombre] = self._rng.standard_normal(forma, dtype=np.float32)
        return feed

    def con_voz(self, voice_path: Path, grafo: bool = True) -> "VoiceConverter":
        """Otro conversor con la misma ContentVec y el mismo RMVPE y otra voz.
        Se construye en otro hilo mientras este sigue sirviendo (FR-39); antes
        de usarlo, preparar() en el hilo que sirve. grafo=False: la voz nueva
        sin grafo CUDA (el reintento si su captura fallo)."""
        otro = copy.copy(self)
        otro._grafo_voz = grafo and self.grafo_cuda
        otro.tiempos_ms = {}
        otro._cache_f0 = CacheF0()
        otro._rng = np.random.default_rng()     # un Generator no es seguro entre hilos
        otro._abrir_voz(Path(voice_path))
        otro.proveedores = {**self.proveedores, "voz": cerrar_perfil(otro._voz)}
        return otro

    def preparar(self) -> None:
        """Captura los grafos CUDA pendientes en el hilo que llama, que tiene
        que ser el que va a convertir (ver EjecucionFija). Sin grafos no hace
        nada. Si la captura falla, este conversor no se usa: hay que
        reconstruirlo con grafo_cuda=False."""
        with self._gpu:
            for ejecutor in (self._ej_contentvec, self._ej_rmvpe, self._ej_rmvpe_cola,
                             self._ej_voz):
                if isinstance(ejecutor, EjecucionFija):
                    ejecutor.capturar()

    # ── consultas ────────────────────────────────────────────────────────
    @property
    def paso(self) -> int:
        """Muestras del host por trama de 10 ms."""
        return self.host_rate // TRAMAS_POR_SEGUNDO

    def usa_gpu(self) -> bool:
        return all(p == CUDA for p in self.proveedores.values())

    def _validar(self, ventana: int, salida: int) -> None:
        if ventana % self.paso or salida % self.paso or not 0 < salida <= ventana:
            raise ValueError("ventana y salida tienen que ser multiplos de 10 ms")

    def _tramas_sintesis(self, out_len: int, tramas: int) -> int:
        """Tramas que sintetiza la voz: la salida mas el margen."""
        return min(out_len // self.paso + MARGEN_TRAMAS, tramas)

    # ── conversion ───────────────────────────────────────────────────────
    def convert(self, window: np.ndarray, out_len: int, pitch_semitones: float = 0.0,
                end_position: int | None = None) -> np.ndarray:
        """Devuelve exactamente out_len muestras: la conversion de las
        ULTIMAS out_len muestras de window. Ambas longitudes, multiplos de
        host_rate / 100. end_position, si se conoce, es la posicion absoluta
        (en muestras del host) del final de la ventana: con ella el F0 de lo
        ya visto se reaprovecha de la llamada anterior."""
        self._validar(len(window), out_len)
        if self.disposicion and (len(window), out_len) != self.disposicion:
            raise ValueError(f"esta conversion esta fijada a {self.disposicion}")
        with self._gpu:
            return self._convertir(window, out_len, pitch_semitones, end_position)

    def _convertir(self, window, out_len, semitonos, fin) -> np.ndarray:
        reloj = _Reloj()
        audio = fx.remuestrear(np.asarray(window, np.float32), self.host_rate, fx.TASA_MODELOS)
        reloj.marca("remuestreo")
        tramas = len(audio) // fx.SALTO_F0
        rasgos = self._contenido(audio, tramas)
        reloj.marca("contentvec")
        f0 = fx.desplazar_f0(self._f0(audio, tramas, out_len // self.paso, fin), semitonos)
        reloj.marca("rmvpe")
        cola = self._tramas_sintesis(out_len, tramas)
        voz = self._ej_voz(self._feed_voz(tramas, cola, rasgos, f0)).reshape(-1)
        reloj.marca("voz")
        salida = fx.remuestrear(voz, self.model_rate, self.host_rate)[-out_len:]
        reloj.marca("remuestreo")
        self.tiempos_ms = reloj.tramos
        return salida

    def _contenido(self, audio: np.ndarray, tramas: int) -> np.ndarray:
        """Rasgos de ContentVec a 10 ms. El relleno por reflexion de la
        derecha hace que la ultima trama cubra el final de la ventana en vez
        de quedarse 15 ms corta."""
        x = np.pad(audio, (0, RELLENO_CONTENTVEC), mode="reflect")[None, :]
        (entrada,), _ = nombres(self._contentvec)
        rasgos = self._ej_contentvec({entrada: x})
        rasgos = np.repeat(rasgos, 2, axis=1)[:, :tramas]
        if rasgos.shape[1] < tramas:
            raise RuntimeError("ContentVec devolvio menos tramas de las esperadas")
        return np.ascontiguousarray(rasgos, dtype=np.float32)

    def f0(self, audio_16k: np.ndarray) -> np.ndarray:
        """F0 de una grabacion de cualquier longitud, fuera de los grafos:
        para comprobaciones, no para el bucle en vivo."""
        mel = fx.log_mel(audio_16k, self._filtros)
        (entrada,), salida = nombres(self._rmvpe)
        opciones = opciones_ejecucion(-1) if self.grafo_cuda else None
        with self._gpu:
            saliencia = self._rmvpe.run([salida], {entrada: fx.rellenar_tramas_rmvpe(mel)[None]},
                                        opciones)[0]
        return fx.decodificar_f0(saliencia[0, :len(audio_16k) // fx.SALTO_F0])

    def _rmvpe_desde(self, audio: np.ndarray, desde: int, tramas: int, ejecutor) -> np.ndarray:
        """F0 de las tramas [desde, tramas) de la ventana."""
        mel = fx.log_mel(audio, self._filtros, desde)
        n = tramas - desde
        x = fx.rellenar_tramas_rmvpe(mel)[None] if desde == 0 else mel[None, :, :n]
        (entrada,), _ = nombres(self._rmvpe)
        return fx.decodificar_f0(ejecutor({entrada: x})[0, :n])

    def _f0(self, audio: np.ndarray, tramas: int, tramas_salida: int,
            fin: int | None) -> np.ndarray:
        """F0 de las `tramas` de la ventana: con posicion, de la cache y la
        cola (cache_f0.py); sin ella, o si no encaja, la ventana entera."""
        if not fin or fin % self.paso:
            self._cache_f0.olvidar()
            return self._rmvpe_desde(audio, 0, tramas, self._ej_rmvpe)
        final = fin // self.paso
        cola = tramas_cola_rmvpe(tramas_salida)
        desde = None
        if self._ej_rmvpe_cola is not None:
            desde = self._cache_f0.desde(final, tramas, cola)
        if desde is None:
            f0 = self._rmvpe_desde(audio, 0, tramas, self._ej_rmvpe)
        else:
            nuevas = self._rmvpe_desde(audio, tramas - cola, tramas, self._ej_rmvpe_cola)
            f0 = self._cache_f0.combinar(final, tramas, desde, nuevas)
        self._cache_f0.guardar(final, f0)
        return f0
