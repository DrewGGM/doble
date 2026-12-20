"""El otro extremo de src/neural/SharedMemoryLayout.h (FR-33).

Espejo exacto del contrato binario de C++: cualquier cambio alla va aqui en el
mismo commit y sube VERSION.

    [cabecera 4096 B] [4 ranuras de peticion] [4 ranuras de respuesta]

Peticion n -> ranura n % 4. Quien escribe pone la marca de la ranura a 0,
copia los datos y escribe la marca n al final; quien lee comprueba la marca
antes y despues de copiar. Dos eventos con nombre ("-req", "-resp") despiertan
al otro lado. Los campos de 64 bits se leen y escriben con un unico acceso
alineado (ctypes), que en x86-64 es atomico.

C++ sube GENERATION antes de cada lanzamiento; este proceso la lee al abrir la
region y la lleva en los 32 bits altos de cada latido. Si un interprete
anterior aun late mientras muere, su latido no pasa por el del nuevo.
"""

import ctypes
import math
import mmap
import struct
import time
from dataclasses import dataclass

import numpy as np

MAGIA = 0x314C4244            # "DBL1"
VERSION = 2
RANURAS = 4
BYTES_CABECERA = 4096
BYTES_CABECERA_RANURA = 64
BYTES_RUTA_VOZ = 1024
BYTES_MENSAJE = 512

# Estado de doble-infer y proveedor real (FR-40).
INICIANDO, CARGANDO, LISTO, FALLO = 0, 1, 2, 3
PROVEEDOR_DESCONOCIDO, PROVEEDOR_CUDA, PROVEEDOR_CPU = 0, 1, 2

# Desplazamientos de la cabecera.
MAGIC, VERSION_OFF, HOST_RATE, MAX_WINDOW, MAX_RESULT = 0, 4, 8, 12, 16
REQUEST_SEQ, RESPONSE_SEQ, HEARTBEAT = 24, 32, 40
STATE, PROVIDER, VRAM_MIB, MODEL_RATE, LOADED_VOICE_SERIAL = 48, 52, 56, 60, 64
VOICE_SERIAL, SHUTDOWN, GENERATION, VOICE_PATH, STATUS_MESSAGE = 68, 72, 76, 128, 1152

# Cabecera de cada ranura. SLOT_END_POSITION, solo en peticiones: posicion
# absoluta (muestras del host) del final de la ventana, que cubre
# [fin - largo, fin). 0 = desconocida.
SLOT_SEQ, SLOT_LENGTH, SLOT_OUT_LENGTH, SLOT_PITCH, SLOT_INFER_MICROS = 0, 8, 12, 16, 16
SLOT_END_POSITION = 24

ACCESO_TOTAL_EVENTO = 0x1F0003
SINCRONIZAR = 0x00100000          # SYNCHRONIZE: basta para esperar a un proceso
ESPERA_CUMPLIDA = 0
ESPERA_FALLIDA = 0xFFFFFFFF
REINTENTOS_VOZ = 3
# Tono previo que acepta el plugin (FR-42): lo que llegue fuera se acota.
MAX_SEMITONOS = 24.0


ALINEACION_RANURA = 64


def bytes_ranura(muestras: int) -> int:
    """Cabecera + muestras, redondeado a 64 B: cada ranura empieza alineada
    a linea de cache y sus campos de 64 bits nunca cruzan una."""
    crudo = BYTES_CABECERA_RANURA + 4 * muestras
    return -(-crudo // ALINEACION_RANURA) * ALINEACION_RANURA


def offset_peticion(ranura: int, max_window: int) -> int:
    return BYTES_CABECERA + ranura * bytes_ranura(max_window)


def offset_respuesta(ranura: int, max_window: int, max_result: int) -> int:
    return offset_peticion(RANURAS, max_window) + ranura * bytes_ranura(max_result)


def bytes_totales(max_window: int, max_result: int) -> int:
    return offset_respuesta(RANURAS, max_window, max_result)


def _kernel32():
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenEventW.restype = ctypes.c_void_p
    k32.OpenEventW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    k32.OpenProcess.restype = ctypes.c_void_p
    k32.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_uint32]
    k32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    k32.WaitForSingleObject.restype = ctypes.c_uint32
    k32.SetEvent.argtypes = [ctypes.c_void_p]
    k32.CloseHandle.argtypes = [ctypes.c_void_p]
    return k32


class Padre:
    """El proceso que lanzo a doble-infer. Si no se puede abrir (ya no
    existe) o no se puede esperar, cuenta como muerto."""

    def __init__(self, pid: int):
        self._k32 = _kernel32()
        self._proceso = self._k32.OpenProcess(SINCRONIZAR, 0, pid)

    def murio(self) -> bool:
        return not self._proceso or \
            self._k32.WaitForSingleObject(self._proceso, 0) in (ESPERA_CUMPLIDA, ESPERA_FALLIDA)

    def cerrar(self) -> None:
        if self._proceso:
            self._k32.CloseHandle(self._proceso)
            self._proceso = None


@dataclass
class Peticion:
    seq: int
    ventana: np.ndarray
    salida: int
    semitonos: float
    fin: int = 0


class Canal:
    """La region de memoria compartida vista desde doble-infer."""

    def __init__(self, nombre: str):
        self._k32 = _kernel32()
        cabecera = mmap.mmap(-1, BYTES_CABECERA, tagname=nombre)
        magia, version = struct.unpack_from("<II", cabecera, MAGIC)
        self.host_rate, self.max_window, self.max_result = struct.unpack_from(
            "<III", cabecera, HOST_RATE)
        (self.generacion,) = struct.unpack_from("<I", cabecera, GENERATION)
        cabecera.close()
        if magia != MAGIA or version != VERSION:
            raise RuntimeError(f"region {nombre} con contrato desconocido")

        self._mem = mmap.mmap(-1, bytes_totales(self.max_window, self.max_result),
                              tagname=nombre)
        self._eventos = [self._k32.OpenEventW(ACCESO_TOTAL_EVENTO, 0, nombre + sufijo)
                         for sufijo in ("-req", "-resp")]
        if not all(self._eventos):
            self.cerrar()
            raise RuntimeError(f"faltan los eventos de {nombre}")

    def cerrar(self) -> None:
        for evento in getattr(self, "_eventos", []):
            if evento:
                self._k32.CloseHandle(evento)
        self._eventos = []
        if not self._mem.closed:
            self._mem.close()

    # ── acceso a campos ────────────────────────────────────────────────
    def _u64(self, offset: int) -> ctypes.c_uint64:
        return ctypes.c_uint64.from_buffer(self._mem, offset)

    def _leer_u32(self, offset: int) -> int:
        return struct.unpack_from("<I", self._mem, offset)[0]

    def _escribir_u32(self, offset: int, valor: int) -> None:
        struct.pack_into("<I", self._mem, offset, valor)

    def _leer_texto(self, offset: int, capacidad: int) -> str:
        crudo = self._mem[offset:offset + capacidad]
        return crudo.split(b"\0", 1)[0].decode("utf-8", errors="replace")

    # ── ordenes de C++ ─────────────────────────────────────────────────
    def esperar_peticion(self, ms: int) -> bool:
        return self._k32.WaitForSingleObject(self._eventos[0], ms) == ESPERA_CUMPLIDA

    def apagado_pedido(self) -> bool:
        return self._leer_u32(SHUTDOWN) == 1

    def voz_pedida(self) -> tuple[int, str]:
        """Serie y ruta de la voz pedida, coherentes entre si. C++ escribe
        serie 0, la ruta y la serie nueva: con serie 0, o si cambia mientras
        se lee la ruta, la esta reescribiendo. Tras REINTENTOS_VOZ intentos
        devuelve (0, "") = nada nuevo; la siguiente vuelta del bucle vuelve
        a mirar."""
        for intento in range(REINTENTOS_VOZ):
            if intento:
                time.sleep(0.001)
            serie = self._leer_u32(VOICE_SERIAL)
            ruta = self._leer_texto(VOICE_PATH, BYTES_RUTA_VOZ)
            if serie and self._leer_u32(VOICE_SERIAL) == serie:
                return serie, ruta
        return 0, ""

    def ultima_peticion(self, atendida: int) -> Peticion | None:
        """La peticion mas reciente si es posterior a `atendida`. Las
        intermedias se saltan a proposito: encolar produce desfase (FR-35)."""
        seq = self._u64(REQUEST_SEQ).value
        if seq <= atendida:
            return None
        base = offset_peticion(seq % RANURAS, self.max_window)
        marca = self._u64(base + SLOT_SEQ)
        if marca.value != seq:
            return None
        largo, salida = struct.unpack_from("<II", self._mem, base + SLOT_LENGTH)
        (semitonos,) = struct.unpack_from("<f", self._mem, base + SLOT_PITCH)
        semitonos = min(max(semitonos, -MAX_SEMITONOS), MAX_SEMITONOS) \
            if math.isfinite(semitonos) else 0.0
        fin = self._u64(base + SLOT_END_POSITION).value
        largo = min(largo, self.max_window)
        ventana = np.frombuffer(self._mem, np.float32, largo,
                                base + BYTES_CABECERA_RANURA).copy()
        if marca.value != seq:      # C++ la reescribio mientras se copiaba
            return None
        return Peticion(seq, ventana, salida, semitonos, fin)

    # ── lo que publica doble-infer ─────────────────────────────────────
    def responder(self, seq: int, muestras: np.ndarray, micros: int) -> None:
        base = offset_respuesta(seq % RANURAS, self.max_window, self.max_result)
        marca = self._u64(base + SLOT_SEQ)
        marca.value = 0
        datos = np.frombuffer(self._mem, np.float32, len(muestras), base + BYTES_CABECERA_RANURA)
        datos[:] = muestras
        self._escribir_u32(base + SLOT_LENGTH, len(muestras))
        self._escribir_u32(base + SLOT_INFER_MICROS, min(micros, 0xFFFFFFFF))
        marca.value = seq
        self._u64(RESPONSE_SEQ).value = seq
        self._k32.SetEvent(self._eventos[1])

    def latido(self) -> None:
        contador = self._u64(HEARTBEAT)
        cuenta = (contador.value + 1) & 0xFFFFFFFF
        contador.value = (self.generacion << 32) | cuenta

    def publicar_estado(self, estado: int, mensaje: str | None = None) -> None:
        if mensaje is not None:
            # Sin partir un caracter UTF-8 por la mitad al recortar.
            texto = mensaje.encode("utf-8")[: BYTES_MENSAJE - 1]
            texto = texto.decode("utf-8", errors="ignore").encode("utf-8")
            self._mem[STATUS_MESSAGE:STATUS_MESSAGE + BYTES_MENSAJE] = (
                texto.ljust(BYTES_MENSAJE, b"\0"))
        self._escribir_u32(STATE, estado)

    def publicar_modelo(self, proveedor: int, vram_mib: int, model_rate: int,
                        serie_voz: int) -> None:
        self._escribir_u32(PROVIDER, proveedor)
        self._escribir_u32(VRAM_MIB, vram_mib)
        self._escribir_u32(MODEL_RATE, model_rate)
        self._escribir_u32(LOADED_VOICE_SERIAL, serie_voz)
