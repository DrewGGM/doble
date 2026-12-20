"""El servidor contra un lado C++ falso escrito con la misma disposicion que
src/neural/SharedMemoryChannel.cpp: crea la region y los eventos, escribe
peticiones y lee respuestas."""

import os
import struct
import subprocess
import sys
import threading
import time

import numpy as np
import pytest

from doble_infer import shm
from doble_infer.servidor import FALLOS_SEGUIDOS, SALIDA_FALLO, Servidor
from tests.falsos_shm import RESULTADO, VENTANA, ConversorFalso, LadoCpp

pytestmark = pytest.mark.skipif(sys.platform != "win32", reason="memoria compartida de Windows")


@pytest.fixture
def entorno():
    lado = LadoCpp()
    creados = []

    def arrancar(retardo_s=0.0, padre=None):
        def crear(_modelos, ruta, _tasa, window_len, out_len, grafo_cuda=True):
            return ConversorFalso.desde_ruta(ruta, retardo_s, (window_len, out_len), grafo_cuda)

        def ejecutar():
            lado.codigo = servidor.ejecutar()

        canal = shm.Canal(lado.nombre)
        servidor = Servidor(canal, None, crear, padre)
        hilo = threading.Thread(target=ejecutar, daemon=True)
        hilo.start()
        creados.append((canal, hilo))
        lado.servidor = servidor
        return hilo

    yield lado, arrancar
    struct.pack_into("<I", lado.mem, shm.SHUTDOWN, 1)
    lado.k32.SetEvent(lado.req)
    for canal, hilo in creados:
        hilo.join(2)
        canal.cerrar()
    lado.cerrar()


def rampa(n=VENTANA):
    return np.arange(n, dtype=np.float32) / n


def test_ida_y_vuelta_con_voz_cargada(entorno):
    lado, arrancar = entorno
    arrancar()
    serie = lado.pedir_voz("C:/voces/personaje_x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie)
    assert lado.u32(shm.STATE) == shm.LISTO
    assert lado.u32(shm.PROVIDER) == shm.PROVEEDOR_CPU
    assert lado.u32(shm.MODEL_RATE) == 40000
    assert "CPU" in lado.texto(shm.STATUS_MESSAGE)

    ventana = rampa()
    lado.pedir(1, ventana, 480, semitonos=0.5)
    salida = lado.respuesta(1)
    assert salida is not None and len(salida) == 480
    assert np.allclose(salida, ventana[-480:] * 2 + 0.5)


def test_el_conversor_se_fija_a_la_region_y_recibe_la_posicion(entorno):
    """La disposicion es la de la region (deja fijar formas y capturar
    grafos) y la posicion absoluta llega tal cual; 0 es "desconocida"."""
    lado, arrancar = entorno
    arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    lado.pedir(1, rampa(), 480, fin=(1 << 40) + 4800)
    assert lado.respuesta(1) is not None
    lado.pedir(2, rampa(), 480)
    assert lado.respuesta(2) is not None
    conversor = lado.servidor.conversor
    assert conversor.disposicion == (VENTANA, RESULTADO)
    assert conversor.fines == [(1 << 40) + 4800, None]


def test_sin_voz_no_responde(entorno):
    lado, arrancar = entorno
    arrancar()
    lado.pedir(1, rampa(), 480)
    assert lado.respuesta(1, plazo_ms=300) is None
    assert lado.u64(shm.RESPONSE_SEQ) == 0


def test_salta_las_peticiones_viejas(entorno):
    lado, arrancar = entorno
    arrancar(retardo_s=0.2)
    lado.pedir_voz("x1.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)

    lado.pedir(1, rampa(), 480)
    time.sleep(0.05)                     # el servidor ya esta con la 1
    lado.pedir(2, rampa() + 1, 480)
    lado.pedir(3, rampa() + 2, 480)
    assert lado.respuesta(1) is not None
    tercera = lado.respuesta(3)
    assert tercera is not None and np.allclose(tercera, rampa()[-480:] + 2)
    assert lado.respuesta(2, plazo_ms=50) is None


def test_cambia_de_voz_sin_dejar_de_servir(entorno):
    lado, arrancar = entorno
    arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    serie = lado.pedir_voz("x3.onnx")
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie)
    lado.pedir(1, rampa(), 480)
    assert np.allclose(lado.respuesta(1), rampa()[-480:] * 3)


def test_una_voz_rota_se_cuenta_y_no_tumba_el_proceso(entorno):
    lado, arrancar = entorno
    hilo = arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    lado.pedir_voz("rota_x9.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.FALLO)
    assert "corrupto" in lado.texto(shm.STATUS_MESSAGE)
    assert hilo.is_alive()
    lado.pedir(1, rampa(), 480)
    assert np.allclose(lado.respuesta(1), rampa()[-480:] * 2)   # sigue la anterior


def test_late_y_se_apaga_cuando_se_le_pide(entorno):
    lado, arrancar = entorno
    hilo = arrancar()
    primero = lado.u64(shm.HEARTBEAT)
    assert lado.esperar(lambda: lado.u64(shm.HEARTBEAT) >= primero + 3)
    struct.pack_into("<I", lado.mem, shm.SHUTDOWN, 1)
    lado.k32.SetEvent(lado.req)
    hilo.join(1.0)
    assert not hilo.is_alive()


def test_late_aunque_una_conversion_tarde(entorno):
    lado, arrancar = entorno
    arrancar(retardo_s=0.8)
    lado.pedir_voz("x1.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    lado.pedir(1, rampa(), 480)
    time.sleep(0.15)                     # ya esta dentro de la conversion
    antes = lado.u64(shm.HEARTBEAT)
    time.sleep(0.5)
    assert lado.u64(shm.HEARTBEAT) >= antes + 3
    assert lado.u64(shm.RESPONSE_SEQ) == 0          # y la conversion sigue en curso


def test_un_bucle_colgado_deja_de_latir(entorno):
    """El latido dice que el bucle avanza, no solo que el proceso vive."""
    lado, arrancar = entorno
    arrancar(retardo_s=2.8)
    lado.pedir_voz("x1.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    lado.pedir(1, rampa(), 480)
    time.sleep(2.3)                      # el bucle lleva > 2 s dentro de convert
    parado = lado.u64(shm.HEARTBEAT)
    time.sleep(0.3)
    assert lado.u64(shm.HEARTBEAT) == parado
    assert lado.respuesta(1, plazo_ms=2000) is not None
    assert lado.esperar(lambda: lado.u64(shm.HEARTBEAT) > parado)


def test_los_grafos_se_capturan_en_el_hilo_que_convierte(entorno):
    lado, arrancar = entorno
    hilo = arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    serie = lado.pedir_voz("x3.onnx")
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie)
    lado.pedir(1, rampa(), 480)
    assert lado.respuesta(1) is not None
    conversor = lado.servidor.conversor
    assert conversor.hilo_captura == conversor.hilo_conversion == hilo.ident
    assert conversor.hilo_carga != hilo.ident


def test_si_la_captura_falla_la_voz_se_recarga_sin_grafo(entorno):
    lado, arrancar = entorno
    arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    serie = lado.pedir_voz("captura_x5.onnx")
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie)
    assert lado.u32(shm.STATE) == shm.LISTO
    assert not lado.servidor.conversor.grafo
    lado.pedir(1, rampa(), 480)
    assert np.allclose(lado.respuesta(1), rampa()[-480:] * 5)


def test_una_ruta_a_medio_escribir_no_se_carga(entorno):
    """C++ escribe serie 0, la ruta y la serie nueva. Con serie 0 no hay
    peticion nueva, aunque la ruta ya haya cambiado."""
    lado, arrancar = entorno
    arrancar()
    serie = lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie)
    struct.pack_into("<I", lado.mem, shm.VOICE_SERIAL, 0)
    campo = b"a_medias_x7.onnx".ljust(shm.BYTES_RUTA_VOZ, b"\0")
    lado.mem[shm.VOICE_PATH:shm.VOICE_PATH + shm.BYTES_RUTA_VOZ] = campo
    time.sleep(0.4)
    assert lado.u32(shm.STATE) == shm.LISTO
    assert lado.u32(shm.LOADED_VOICE_SERIAL) == serie
    struct.pack_into("<I", lado.mem, shm.VOICE_SERIAL, serie + 1)
    assert lado.esperar(lambda: lado.u32(shm.LOADED_VOICE_SERIAL) == serie + 1)
    lado.pedir(1, rampa(), 480)
    assert np.allclose(lado.respuesta(1), rampa()[-480:] * 7)


def test_sale_cuando_muere_el_padre(entorno):
    lado, arrancar = entorno
    padre = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    try:
        hilo = arrancar(padre=shm.Padre(padre.pid))
        time.sleep(0.3)
        assert hilo.is_alive()
        padre.kill()
        padre.wait(5)
        hilo.join(2.0)
        assert not hilo.is_alive() and lado.codigo == 0
    finally:
        padre.kill()


def test_un_padre_que_ya_no_existe_cuenta_como_muerto():
    padre = subprocess.Popen([sys.executable, "-c", "pass"])
    padre.wait(10)
    vigilado = shm.Padre(padre.pid)
    assert vigilado.murio()
    vigilado.cerrar()


def test_un_fallo_suelto_no_toca_el_estado_y_cinco_seguidos_salen(entorno):
    lado, arrancar = entorno
    hilo = arrancar()
    lado.pedir_voz("falla_x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    mensaje = lado.texto(shm.STATUS_MESSAGE)
    for seq in range(1, FALLOS_SEGUIDOS):
        lado.pedir(seq, rampa(), 480)
        assert lado.esperar(lambda s=seq: len(lado.servidor.conversor.fines) == s)
        assert lado.u32(shm.STATE) == shm.LISTO
        assert lado.texto(shm.STATUS_MESSAGE) == mensaje
    lado.pedir(FALLOS_SEGUIDOS, rampa(), 480)
    hilo.join(2.0)
    assert not hilo.is_alive() and lado.codigo == SALIDA_FALLO
    assert lado.u32(shm.STATE) == shm.FALLO
    assert "no responde" in lado.texto(shm.STATUS_MESSAGE)


def test_un_acierto_reinicia_la_cuenta_de_fallos(entorno):
    lado, arrancar = entorno
    hilo = arrancar()
    lado.pedir_voz("x2.onnx")
    assert lado.esperar(lambda: lado.u32(shm.STATE) == shm.LISTO)
    servidor = lado.servidor
    servidor._fallos = FALLOS_SEGUIDOS - 1
    lado.pedir(1, rampa(), 480)
    assert lado.respuesta(1) is not None
    assert servidor._fallos == 0 and hilo.is_alive()


@pytest.mark.parametrize("muestras", [0, 1, 15, 16, 4800, 52800, 52801])
def test_las_ranuras_van_alineadas_a_64_bytes(muestras):
    ranura = shm.bytes_ranura(muestras)
    assert ranura % 64 == 0 and 0 <= ranura - (64 + 4 * muestras) < 64
    assert shm.offset_respuesta(1, muestras, 7) % 64 == 0


def test_region_ajena_se_rechaza():
    with pytest.raises(RuntimeError):
        shm.Canal(f"Local\\DobleTestVacia-{os.getpid()}")


def test_el_proceso_blindado_no_abre_sockets_ni_escribe():
    codigo = ("from doble_infer.servidor import blindar_proceso\n"
              "blindar_proceso()\n"
              "print('no deberia verse')\n"
              "import _socket, socket\n"
              "for crear in (socket.socket, _socket.socket, socket.create_connection,\n"
              "              socket.socketpair):\n"
              "    try:\n"
              "        crear(('127.0.0.1', 9)) if crear is socket.create_connection else crear()\n"
              "    except PermissionError:\n"
              "        continue\n"
              "    raise SystemExit(1)\n"
              "assert isinstance(socket.socket, type)\n"
              "raise SystemExit(7)\n")
    resultado = subprocess.run([sys.executable, "-c", codigo], capture_output=True, timeout=60)
    assert resultado.returncode == 7
    assert resultado.stdout == b"" and resultado.stderr == b""
