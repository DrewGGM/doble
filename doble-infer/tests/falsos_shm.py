"""Los dos lados falsos de la memoria compartida: el plugin (escrito con la
misma disposicion que src/neural/SharedMemoryChannel.cpp) y un conversor que
devuelve la cola de la ventana por un factor que identifica la voz."""

import ctypes
import itertools
import mmap
import os
import struct
import threading
import time

import numpy as np

from doble_infer import shm

TASA, VENTANA, RESULTADO = 48000, 4800, 960
_numeros = itertools.count()


class LadoCpp:
    def __init__(self, voces):
        self.voces = voces              # la biblioteca: pedir_voz recibe nombres
        self.nombre = f"Local\\DobleTest-{os.getpid()}-{next(_numeros)}"
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.CreateEventW.restype = ctypes.c_void_p
        k32.CreateEventW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_wchar_p]
        k32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        k32.SetEvent.argtypes = [ctypes.c_void_p]
        k32.CloseHandle.argtypes = [ctypes.c_void_p]
        self.k32 = k32
        self.mem = mmap.mmap(-1, shm.bytes_totales(VENTANA, RESULTADO), tagname=self.nombre)
        self.req = k32.CreateEventW(None, 0, 0, self.nombre + "-req")
        self.resp = k32.CreateEventW(None, 0, 0, self.nombre + "-resp")
        struct.pack_into("<IIIII", self.mem, 0, shm.MAGIA, shm.VERSION, TASA, VENTANA, RESULTADO)
        self.serie = 0

    def u32(self, offset):
        return struct.unpack_from("<I", self.mem, offset)[0]

    def u64(self, offset):
        return struct.unpack_from("<Q", self.mem, offset)[0]

    def texto(self, offset):
        return self.mem[offset:offset + shm.BYTES_MENSAJE].split(b"\0", 1)[0].decode()

    def pedir(self, seq, ventana, salida, semitonos=0.0, fin=0):
        base = shm.offset_peticion(seq % shm.RANURAS, VENTANA)
        struct.pack_into("<Q", self.mem, base, 0)
        struct.pack_into("<IIf", self.mem, base + 8, len(ventana), salida, semitonos)
        struct.pack_into("<Q", self.mem, base + shm.SLOT_END_POSITION, fin)
        self.mem[base + 64:base + 64 + 4 * len(ventana)] = ventana.astype(np.float32).tobytes()
        struct.pack_into("<Q", self.mem, base, seq)
        struct.pack_into("<Q", self.mem, shm.REQUEST_SEQ, seq)
        self.k32.SetEvent(self.req)

    def respuesta(self, seq, plazo_ms=2000):
        limite = time.monotonic() + plazo_ms / 1000
        while time.monotonic() < limite:
            if self.u64(shm.RESPONSE_SEQ) >= seq:
                break
            self.k32.WaitForSingleObject(self.resp, 20)
        base = shm.offset_respuesta(seq % shm.RANURAS, VENTANA, RESULTADO)
        if self.u64(base) != seq:
            return None
        largo = self.u32(base + 8)
        return np.frombuffer(self.mem[base + 64:base + 64 + 4 * largo], np.float32)

    def pedir_voz(self, nombre):
        return self.pedir_ruta(str(self.voces / nombre))

    def pedir_ruta(self, ruta):
        campo = ruta.encode().ljust(shm.BYTES_RUTA_VOZ, b"\0")
        self.mem[shm.VOICE_PATH:shm.VOICE_PATH + shm.BYTES_RUTA_VOZ] = campo
        self.serie += 1
        struct.pack_into("<I", self.mem, shm.VOICE_SERIAL, self.serie)
        return self.serie

    def esperar(self, condicion, plazo_s=3.0):
        limite = time.monotonic() + plazo_s
        while time.monotonic() < limite:
            if condicion():
                return True
            time.sleep(0.01)
        return False

    def cerrar(self):
        self.mem.close()
        for h in (self.req, self.resp):
            self.k32.CloseHandle(h)


class ConversorFalso:
    """Devuelve la cola de la ventana por un factor que identifica la voz."""

    model_rate = 40000

    def __init__(self, factor, retardo_s=0.0, disposicion=None, falla=False,
                 grafo=True, captura_rota=False, corta=False, nan=False):
        self.factor = factor
        self.corta = corta
        self.nan = nan
        self.retardo_s = retardo_s
        self.disposicion = disposicion
        self.falla = falla
        self.grafo = grafo
        self.captura_rota = captura_rota
        self.fines = []
        self.hilo_carga = threading.get_ident()
        self.hilo_captura = self.hilo_conversion = None

    @classmethod
    def desde_ruta(cls, ruta, retardo_s, disposicion, grafo):
        return cls(float(ruta.stem.split("x")[-1]), retardo_s, disposicion,
                   "falla" in ruta.stem, grafo, "captura" in ruta.stem, "corta" in ruta.stem,
                   "nan" in ruta.stem)

    def preparar(self):
        if self.captura_rota and self.grafo:
            raise RuntimeError("captura invalidada")
        self.hilo_captura = threading.get_ident()

    def usa_gpu(self):
        return False

    def con_voz(self, ruta, grafo=True):
        if "rota" in ruta.stem:
            raise RuntimeError("modelo corrupto")
        return ConversorFalso.desde_ruta(ruta, self.retardo_s, self.disposicion, grafo)

    def convert(self, ventana, salida, semitonos, fin=None):
        self.hilo_conversion = threading.get_ident()
        self.fines.append(fin)
        time.sleep(self.retardo_s)
        if self.falla:
            raise RuntimeError("la GPU no responde")
        salida -= 1 if self.corta else 0
        factor = np.nan if self.nan else self.factor
        return (ventana[-salida:] * factor + semitonos).astype(np.float32)
