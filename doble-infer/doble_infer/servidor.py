"""El bucle en vivo de doble-infer: atiende al plugin por memoria compartida.

Lo arranca y supervisa el plugin (FR-32):

    python -m doble_infer serve --shm NOMBRE [--padre PID]

Reglas del proceso:
  · No abre sockets: se anulan al arrancar (blueprint §4.3, verificable).
  · No escribe en stdout ni stderr: no tiene consola y nadie lee esas
    tuberias. Todo lo que tenga que contar va al mensaje de estado.
  · Late desde un hilo propio cada LATIDO_S, pero solo mientras el bucle
    principal haya dado una vuelta hace menos de PLAZO_VUELTA_S: si el bucle
    se cuelga (una conversion que no vuelve), el latido se para y el
    supervisor de C++ lo detecta. Las cargas no bloquean el bucle.
  · Antes de tener voz cargada no responde: el plugin cae a seco solo.
  · Si el proceso padre (--padre) muere, sale: no queda huerfano en la GPU.
  · Si FALLOS_SEGUIDOS conversiones seguidas fallan, publica FALLO y sale con
    codigo 1: el supervisor de C++ lo relanza. Un fallo suelto no toca el
    estado: LISTO y FALLO solo salen de la carga de una voz.
  · Solo carga voces de la biblioteca (rutas.dir_voces): la ruta llega por la
    memoria compartida y sale de un preset, que puede venir de cualquier sitio.
  · Una carga que pasa de PLAZO_CARGA_S no va a terminar: publica FALLO y sale
    con codigo 1. El latido no lo detectaria, porque el bucle sigue girando.

Carga y cambio de voz (FR-39). El hilo de carga abre las sesiones, reescribe
la voz y la calienta con ejecuciones normales, que conviven con la voz
anterior, que sigue convirtiendo. Los grafos CUDA no se capturan ahi:
ONNX Runtime los guarda por hilo, asi que los captura el bucle principal
(preparar()) antes de cambiar de conversor, con el candado de la GPU y sin
ninguna carga en marcha. En un cambio de voz solo se captura el
sintetizador nuevo: 40 ms medidos en la RTX 5060, durante los que no se
convierte; la peticion que llegue entonces sale con ese retraso (con trozo de
80 ms aun cabe en plazo). Mientras carga, la voz anterior siguio convirtiendo
a 20-45 ms por llamada. Si la captura falla, la misma voz se recarga sin
grafo.
"""

import _socket
import os
import queue
import socket
import sys
import threading
import time
from pathlib import Path

import numpy as np

from doble_infer import shm
from doble_infer.model import VoiceConverter
from doble_infer.rutas import dir_voces
from doble_infer.sesiones import memoria_gpu_mb

ESPERA_MS = 100
LATIDO_S = 0.1
PLAZO_VUELTA_S = 2.0
FALLOS_SEGUIDOS = 5
SALIDA_FALLO = 1
# La primera carga (ContentVec, RMVPE, la voz y sus calentamientos) tarda
# segundos; esto es un orden de magnitud mas.
PLAZO_CARGA_S = 120.0


def _sin_red(*_args, **_kwargs):
    raise PermissionError("doble-infer no abre conexiones de red")


class _SocketProhibido:
    """Sustituye a la clase socket: instanciarla falla."""

    def __new__(_cls, *_args, **_kwargs):
        _sin_red()


def blindar_proceso() -> None:
    """Sin red y sin salida por consola, tambien para el codigo nativo."""
    for modulo in (socket, _socket):
        modulo.socket = _SocketProhibido
        for nombre in ("socketpair", "create_connection", "create_server", "fromfd"):
            if hasattr(modulo, nombre):
                setattr(modulo, nombre, _sin_red)
    nulo = os.open(os.devnull, os.O_WRONLY)
    for descriptor in (1, 2):
        os.dup2(nulo, descriptor)
    # Vive lo que viva el proceso: no hay with que cerrarlo.
    sys.stdout = sys.stderr = open(os.devnull, "w", encoding="utf-8")  # noqa: SIM115


class Servidor:
    def __init__(self, canal: shm.Canal, dir_modelos: Path, crear=VoiceConverter,
                 padre: shm.Padre | None = None, biblioteca: Path | None = None):
        self.canal = canal
        self.dir_modelos = dir_modelos
        self.crear = crear
        self.padre = padre
        self.biblioteca = (biblioteca or dir_voces()).resolve()
        self.conversor = None
        self.serie_pedida = 0
        self.atendida = 0
        self._fallos = 0
        self._carga: threading.Thread | None = None
        self._carga_desde = 0.0
        self._cargados: queue.SimpleQueue = queue.SimpleQueue()
        self._parar = threading.Event()
        self._vuelta = time.monotonic()

    def ejecutar(self) -> int:
        """Devuelve el codigo de salida: 0 si se le pidio parar o murio el
        padre, SALIDA_FALLO si las conversiones no dejan de fallar."""
        self.canal.publicar_estado(shm.INICIANDO, "esperando voz")
        latido = threading.Thread(target=self._latir, daemon=True)
        latido.start()
        try:
            while not self._debe_parar():
                self._vuelta = time.monotonic()
                self.canal.esperar_peticion(ESPERA_MS)
                self._instalar()
                self._revisar_voz()
                if not self._atender() or self._carga_colgada():
                    return SALIDA_FALLO
            return 0
        finally:
            self._parar.set()
            latido.join(1.0)

    def _latir(self) -> None:
        while True:
            if time.monotonic() - self._vuelta < PLAZO_VUELTA_S:
                self.canal.latido()
            if self._parar.wait(LATIDO_S):
                return

    def _debe_parar(self) -> bool:
        return self.canal.apagado_pedido() or (self.padre is not None and self.padre.murio())

    def _revisar_voz(self) -> None:
        serie, ruta = self.canal.voz_pedida()
        ocupado = (self._carga and self._carga.is_alive()) or not self._cargados.empty()
        if serie in (0, self.serie_pedida) or ocupado:
            return
        self.serie_pedida = serie
        if not self._en_biblioteca(ruta):
            self.canal.publicar_estado(shm.FALLO, f"{Path(ruta).name}: no es una voz de "
                                       f"{self.biblioteca}")
            return
        self.canal.publicar_estado(shm.CARGANDO, f"cargando {Path(ruta).name}")
        self._lanzar_carga(serie, ruta, grafo=True)

    def _en_biblioteca(self, ruta: str) -> bool:
        voz = Path(ruta)
        return voz.is_absolute() and voz.suffix.lower() == ".onnx" and \
            voz.resolve().parent == self.biblioteca

    def _lanzar_carga(self, serie: int, ruta: str, grafo: bool) -> None:
        self._carga = threading.Thread(target=self._cargar, args=(serie, ruta, grafo),
                                       daemon=True)
        self._carga_desde = time.monotonic()
        self._carga.start()

    def _carga_colgada(self) -> bool:
        if not (self._carga and self._carga.is_alive()) or \
                time.monotonic() - self._carga_desde < PLAZO_CARGA_S:
            return False
        self.canal.publicar_estado(shm.FALLO, f"la carga no termino en {PLAZO_CARGA_S:.0f} s")
        return True

    def _cargar(self, serie: int, ruta: str, grafo: bool) -> None:
        """Hilo de carga: construye el conversor y lo deja en la cola para
        que el bucle principal lo prepare y lo instale."""
        try:
            antes = memoria_gpu_mb()
            if self.conversor is None:
                # La disposicion es la de la region: el plugin la abre con
                # exactamente su ventana y su salida, y asi el conversor
                # puede fijar formas y capturar grafos CUDA.
                nuevo = self.crear(self.dir_modelos, Path(ruta), self.canal.host_rate,
                                   window_len=self.canal.max_window,
                                   out_len=self.canal.max_result, grafo_cuda=grafo)
            else:
                nuevo = self.conversor.con_voz(Path(ruta), grafo=grafo)
        except Exception as error:          # noqa: BLE001 — el fallo se cuenta al plugin
            self.canal.publicar_estado(shm.FALLO, f"no se pudo cargar {ruta}: {error}")
            return
        self._cargados.put((serie, ruta, nuevo, antes, grafo))

    def _instalar(self) -> None:
        """Bucle principal: captura los grafos del conversor recien cargado
        en este hilo, el que va a convertir, y solo entonces lo pone a servir."""
        try:
            serie, ruta, nuevo, antes, grafo = self._cargados.get_nowait()
        except queue.Empty:
            return
        try:
            nuevo.preparar()
        except Exception as error:          # noqa: BLE001 — se reintenta sin grafo
            if not grafo:
                self.canal.publicar_estado(shm.FALLO, f"no se pudo preparar {ruta}: {error}")
                return
            self.canal.publicar_estado(shm.CARGANDO, f"{Path(ruta).name} sin grafo CUDA: {error}")
            self._lanzar_carga(serie, ruta, grafo=False)
            return
        despues = memoria_gpu_mb()
        vram = int(despues - antes) if antes is not None and despues is not None else 0
        proveedor = shm.PROVEEDOR_CUDA if nuevo.usa_gpu() else shm.PROVEEDOR_CPU
        self.conversor = nuevo
        self._fallos = 0
        self.canal.publicar_modelo(proveedor, max(vram, 0), nuevo.model_rate, serie)
        aviso = "" if nuevo.usa_gpu() else " · AVISO: la inferencia corre en CPU"
        if getattr(nuevo, "aviso", None):
            aviso += f" · {nuevo.aviso}"
        self.canal.publicar_estado(shm.LISTO, f"{Path(ruta).stem}{aviso}")

    def _atender(self) -> bool:
        """False si hay que rendirse: demasiados fallos seguidos."""
        peticion = self.canal.ultima_peticion(self.atendida)
        if peticion is None:
            return True
        self.atendida = peticion.seq
        conversor = self.conversor
        if conversor is None or peticion.salida > self.canal.max_result:
            return True
        inicio = time.perf_counter()
        try:
            salida = conversor.convert(peticion.ventana, peticion.salida, peticion.semitonos,
                                       peticion.fin or None)
            # El plugin descarta en silencio una respuesta de otra longitud:
            # sin esto sonaria seco para siempre con la voz LISTA.
            if len(salida) != peticion.salida:
                raise ValueError(f"la voz devolvio {len(salida)} muestras de {peticion.salida}")
            if not np.isfinite(salida).all():
                raise ValueError("la voz devolvio muestras no finitas")
        except Exception as error:          # noqa: BLE001 — un trozo perdido, no el proceso
            self._fallos += 1
            if self._fallos < FALLOS_SEGUIDOS:
                return True
            self.canal.publicar_estado(
                shm.FALLO, f"{self._fallos} conversiones seguidas fallaron: {error}")
            return False
        self._fallos = 0
        micros = int((time.perf_counter() - inicio) * 1e6)
        self.canal.responder(peticion.seq, salida, micros)
        return True


def servir(nombre: str, dir_modelos: Path, padre: shm.Padre | None = None) -> int:
    """`padre` ya abierto: __main__ lo abre antes de importar nada pesado,
    para no perderle si muere mientras se cargan onnx y onnxruntime."""
    blindar_proceso()
    canal = shm.Canal(nombre)
    try:
        return Servidor(canal, dir_modelos, padre=padre).ejecutar()
    finally:
        canal.cerrar()
        if padre is not None:
            padre.cerrar()
