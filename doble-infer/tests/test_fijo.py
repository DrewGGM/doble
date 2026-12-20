"""Reescritura del sintetizador y ejecucion con formas fijas, en CPU."""

import threading

import numpy as np
import onnxruntime as ort
import pytest

from doble_infer.fijo import (
    RUIDO_FUENTE,
    RUIDO_LATENTE,
    EjecucionFija,
    fijar_voz,
    opciones_ejecucion,
)
from doble_infer.model import CONTENTVEC, RMVPE
from doble_infer.sesiones import CPU, CUDA, crear_sesion, descartar
from tests.conftest import CANALES_LATENTES

TRAMAS, COLA = 30, 14


def _feed(tramas=TRAMAS, semilla=0):
    rng = np.random.default_rng(semilla)
    return {
        "phone": rng.standard_normal((1, tramas, 768)).astype(np.float32),
        "pitch": np.ones((1, tramas), np.int64),
        "pitchf": rng.uniform(100, 300, (1, tramas)).astype(np.float32),
        "sid": np.zeros(1, np.int64),
    }


def _sesion(modelo):
    return ort.InferenceSession(modelo if isinstance(modelo, bytes) else str(modelo),
                                providers=[CPU])


def test_el_ruido_pasa_a_ser_entradas_con_la_forma_del_original(modelos_falsos):
    modelo, formas, tasa = fijar_voz(modelos_falsos / "ruido.onnx", TRAMAS, COLA)
    assert tasa == 16000
    assert formas == {RUIDO_LATENTE: (1, CANALES_LATENTES, TRAMAS),
                      RUIDO_FUENTE: (1, COLA * 160, 1)}
    sesion = _sesion(modelo)
    assert {e.name for e in sesion.get_inputs()} == {"phone", "pitch", "pitchf", "sid",
                                                     RUIDO_LATENTE, RUIDO_FUENTE}
    rng = np.random.default_rng(1)
    ruido = {k: rng.standard_normal(v).astype(np.float32) for k, v in formas.items()}
    salida = sesion.run(None, {**_feed(), **ruido})[0]
    esperada = np.concatenate([ruido[RUIDO_FUENTE].ravel(), ruido[RUIDO_LATENTE].ravel()])
    assert np.array_equal(salida.ravel(), esperada)

    original = _sesion(modelos_falsos / "ruido.onnx")
    aleatoria = original.run(None, {**_feed(), "frames": np.array([COLA], np.int64)})[0]
    assert aleatoria.shape == salida.shape


def test_sin_ruido_solo_fija_la_cola(modelos_falsos):
    modelo, formas, _ = fijar_voz(modelos_falsos / "eco.onnx", TRAMAS, COLA)
    assert formas == {}
    fija = _sesion(modelo).run(None, _feed())[0]
    libre = _sesion(modelos_falsos / "eco.onnx").run(
        None, {**_feed(), "frames": np.array([COLA], np.int64)})[0]
    assert np.array_equal(fija, libre)


def test_un_modelo_que_no_es_un_sintetizador_se_rechaza(modelos_falsos):
    with pytest.raises(ValueError):
        fijar_voz(modelos_falsos / CONTENTVEC, TRAMAS, COLA)


def test_la_ejecucion_fija_da_lo_mismo_y_no_comparte_memoria(modelos_falsos):
    modelo, _, _ = fijar_voz(modelos_falsos / "eco.onnx", TRAMAS, COLA)
    sesion = _sesion(modelo)
    fija = EjecucionFija(sesion, _feed(), None)
    primera = fija(_feed(semilla=1))
    copia = primera.copy()
    segunda = fija(_feed(semilla=2))
    assert np.array_equal(primera, copia)               # la segunda no la piso
    assert np.array_equal(segunda, sesion.run(None, _feed(semilla=2))[0])


def test_la_ejecucion_fija_rechaza_otra_forma(modelos_falsos):
    modelo, _, _ = fijar_voz(modelos_falsos / "eco.onnx", TRAMAS, COLA)
    fija = EjecucionFija(_sesion(modelo), _feed(), None)
    with pytest.raises(ValueError):
        fija(_feed(tramas=TRAMAS + 1))


def _hay_cuda() -> bool:
    try:
        if hasattr(ort, "preload_dlls"):
            ort.preload_dlls()
        ort.OrtValue.ortvalue_from_numpy(np.zeros(1, np.float32), "cuda", 0)
    except Exception:           # noqa: BLE001 — sin GPU o sin las DLL de CUDA
        return False
    return True


@pytest.mark.skipif(not _hay_cuda(), reason="sin GPU CUDA")
def test_el_grafo_es_del_hilo_que_lo_captura(modelos_locales):
    """ONNX Runtime guarda el grafo por hilo: ejecutar sin haber capturado
    en el hilo que llama es un error, no una captura en pleno servicio."""
    sesion = crear_sesion(modelos_locales / RMVPE, [CUDA, CPU], grafo_cuda=True)
    try:
        rng = np.random.default_rng(5)
        ejemplo = {"input": rng.standard_normal((1, 128, 32)).astype(np.float32)}
        fija = EjecucionFija(sesion, ejemplo, 0)
        with pytest.raises(RuntimeError):
            fija(ejemplo)
        fija.capturar()
        otra = {"input": rng.standard_normal((1, 128, 32)).astype(np.float32)}
        normal = sesion.run(None, otra, opciones_ejecucion(-1))[0]
        assert np.allclose(fija(otra), normal, atol=1e-4)

        errores = []

        def desde_otro_hilo():
            try:
                fija(otra)
            except RuntimeError as error:
                errores.append(error)

        hilo = threading.Thread(target=desde_otro_hilo)
        hilo.start()
        hilo.join()
        assert len(errores) == 1
    finally:
        descartar(sesion)
