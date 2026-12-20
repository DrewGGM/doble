import numpy as np
import pytest
from scipy.signal import butter, sosfiltfilt

from doble_infer.model import VoiceConverter
from doble_infer.sesiones import CPU
from tests.conftest import BIN_TONO

F0_FALSO = 10 * 2 ** ((20 * BIN_TONO + 1997.3794084376191) / 1200)


def ruido_de_voz(segundos, tasa, semilla=1):
    """Ruido limitado a 4 kHz: sobrevive intacto al paso por 16 kHz."""
    ruido = np.random.default_rng(semilla).standard_normal(int(segundos * tasa))
    sos = butter(8, 4000, fs=tasa, output="sos")
    return (0.3 * sosfiltfilt(sos, ruido)).astype(np.float32)


def conversor(modelos, voz, tasa):
    return VoiceConverter(modelos, modelos / voz, tasa, providers=[CPU])


@pytest.mark.parametrize("tasa", [44100, 48000])
@pytest.mark.parametrize("ventana_ms,salida_ms", [(1000, 100), (500, 40), (2000, 200), (100, 100)])
def test_devuelve_exactamente_out_len(modelos_falsos, tasa, ventana_ms, salida_ms):
    vc = conversor(modelos_falsos, "eco.onnx", tasa)
    ventana = ruido_de_voz(ventana_ms / 1000, tasa)
    salida = vc.convert(ventana, salida_ms * tasa // 1000)
    assert salida.dtype == np.float32
    assert len(salida) == salida_ms * tasa // 1000
    assert np.all(np.isfinite(salida))


@pytest.mark.parametrize("tasa", [44100, 48000])
def test_la_salida_es_la_cola_de_la_ventana(modelos_falsos, tasa):
    """Con la voz "eco", convertir es reconstruir: cualquier desfase en la
    contabilidad de tramas se ve como error grande."""
    vc = conversor(modelos_falsos, "eco.onnx", tasa)
    ventana = ruido_de_voz(1.0, tasa)
    out_len = 8 * vc.paso
    salida = vc.convert(ventana, out_len)
    error = np.sqrt(np.mean((salida - ventana[-out_len:]) ** 2))
    senal = np.sqrt(np.mean(ventana[-out_len:] ** 2))
    assert 20 * np.log10(error / senal) < -25.0


def test_una_muestra_de_desfase_se_detecta(modelos_falsos):
    """Comprueba que el test de alineacion tiene dientes."""
    vc = conversor(modelos_falsos, "eco.onnx", 48000)
    ventana = ruido_de_voz(1.0, 48000)
    salida = vc.convert(ventana, 4800)
    error = np.sqrt(np.mean((salida - ventana[-4801:-1]) ** 2))
    assert 20 * np.log10(error / np.sqrt(np.mean(ventana ** 2))) > -25.0


@pytest.mark.parametrize("semitonos", [0.0, 7.0, -12.0])
def test_el_tono_previo_llega_al_sintetizador(modelos_falsos, semitonos):
    vc = conversor(modelos_falsos, "tono.onnx", 48000)
    salida = vc.convert(ruido_de_voz(0.5, 48000), 4800, pitch_semitones=semitonos)
    centro = salida[480:-480]       # lejos de los bordes del remuestreo
    assert np.allclose(centro, F0_FALSO * 2 ** (semitonos / 12), rtol=1e-3)


def test_informa_el_proveedor_que_ejecuto_cada_modelo(modelos_falsos):
    vc = conversor(modelos_falsos, "eco.onnx", 48000)
    assert set(vc.proveedores) == {"contentvec", "rmvpe", "voz"}
    assert all(p == CPU for p in vc.proveedores.values())
    assert not vc.usa_gpu()


@pytest.mark.parametrize("ventana,salida", [(48000, 0), (48000, 48001), (48001, 480), (48000, 500)])
def test_rechaza_longitudes_que_no_son_tramas_de_10_ms(modelos_falsos, ventana, salida):
    vc = conversor(modelos_falsos, "eco.onnx", 48000)
    with pytest.raises(ValueError):
        vc.convert(np.zeros(ventana, np.float32), salida)
