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


# ── disposicion fija ─────────────────────────────────────────────────────
def test_la_disposicion_fija_da_lo_mismo_que_la_dinamica(modelos_falsos):
    ventana = ruido_de_voz(1.0, 48000)
    libre = conversor(modelos_falsos, "eco.onnx", 48000).convert(ventana, 4800)
    vc = VoiceConverter(modelos_falsos, modelos_falsos / "eco.onnx", 48000, providers=[CPU],
                        window_len=len(ventana), out_len=4800)
    assert not vc.grafo_cuda            # sin CUDA no hay grafo, pero si formas fijas
    assert np.allclose(vc.convert(ventana, 4800), libre, atol=1e-6)
    with pytest.raises(ValueError):
        vc.convert(ventana[:-480], 4800)


def test_la_voz_fija_recibe_ruido_nuevo_en_cada_llamada(modelos_falsos):
    vc = VoiceConverter(modelos_falsos, modelos_falsos / "ruido.onnx", 16000, providers=[CPU],
                        window_len=4800, out_len=1600)
    ventana = ruido_de_voz(0.3, 16000)
    assert not np.array_equal(vc.convert(ventana, 1600), vc.convert(ventana, 1600))


def test_una_voz_que_no_se_deja_fijar_sigue_con_formas_libres(modelos_falsos, tmp_path):
    """Un ruido que no es normal estandar no se puede pasar a entrada: la voz
    se queda con formas libres, funciona igual y el estado lo cuenta."""
    import onnx
    from onnx import helper

    modelo = onnx.load(modelos_falsos / "eco.onnx")
    modelo.graph.node.append(helper.make_node(
        "RandomNormalLike", ["phone"], ["sobra"], name="/raro/RandomNormalLike", mean=1.0))
    ajeno = tmp_path / "ajeno.onnx"
    onnx.save(modelo, ajeno)
    ventana = ruido_de_voz(1.0, 48000)
    vc = VoiceConverter(modelos_falsos, ajeno, 48000, providers=[CPU],
                        window_len=len(ventana), out_len=4800)
    assert "formas libres" in vc.aviso
    libre = conversor(modelos_falsos, "eco.onnx", 48000).convert(ventana, 4800)
    assert np.allclose(vc.convert(ventana, 4800), libre, atol=1e-6)
    assert vc.con_voz(modelos_falsos / "eco.onnx").aviso is None


# ── cache de F0 ──────────────────────────────────────────────────────────
class _Contador:
    def __init__(self, ejecutor):
        self.ejecutor, self.llamadas = ejecutor, 0

    def __call__(self, feed):
        self.llamadas += 1
        return self.ejecutor(feed)


def _local(modelos, fija, ventana, salida):
    disposicion = {"window_len": ventana, "out_len": salida} if fija else {}
    vc = VoiceConverter(modelos, modelos / "tono.onnx", 48000, providers=[CPU], **disposicion)
    vc._ej_rmvpe = _Contador(vc._ej_rmvpe)
    vc._ej_rmvpe_cola = _Contador(vc._ej_rmvpe_cola)
    return vc


BORDE_MEL = 4


@pytest.mark.parametrize("fija", [False, True])
def test_la_cache_de_f0_da_lo_mismo_que_recalcular_la_ventana(modelos_locales, fija):
    """Con un RMVPE que mira cada trama por separado, la cola + cache tiene
    que reproducir el F0 de la ventana entera, trama a trama: la salida solo
    usa las ultimas, asi que se compara el F0 que llega a la voz, salvo las
    primeras BORDE_MEL tramas."""
    trozo, salida, ventana = 3840, 4800, 52800
    voz = ruido_de_voz(3.0, 48000, semilla=4)
    entrada = np.concatenate([np.zeros(ventana, np.float32), voz])
    con, sin = _local(modelos_locales, fija, ventana, salida), _local(
        modelos_locales, fija, ventana, salida)
    f0 = {}
    for vc in (con, sin):
        def capturar(*args, vc=vc, original=vc._f0):
            f0[vc] = original(*args)
            return f0[vc]
        vc._f0 = capturar
    fines = range(ventana + trozo, len(entrada) + 1, trozo)
    for fin in fines:
        a = con.convert(entrada[fin - ventana:fin], salida, end_position=fin)
        b = sin.convert(entrada[fin - ventana:fin], salida)
        # Las primeras tramas de una ventana recalculada ven el relleno del
        # STFT del mel; las de la cache se calcularon con su audio real.
        assert np.allclose(f0[con][BORDE_MEL:], f0[sin][BORDE_MEL:], rtol=1e-4), fin
        assert np.allclose(a, b, rtol=1e-4), fin
    assert con._ej_rmvpe.llamadas == 1                      # solo la primera
    assert con._ej_rmvpe_cola.llamadas == len(fines) - 1
    assert sin._ej_rmvpe_cola.llamadas == 0


@pytest.mark.parametrize("fines", [
    [52800 + 3840, 52800 + 3840 + 3840 * 4],     # hueco mayor que la cola
    [52800 + 3840 * 5, 52800 + 3840],            # vuelta atras
    [52800 + 3840, 52800 + 3840 * 2 + 7],        # no cae en trama de 10 ms
    [52800 + 3840, None],                        # sin posicion
])
def test_si_la_posicion_no_encaja_se_recalcula_la_ventana(modelos_locales, fines):
    vc = _local(modelos_locales, True, 52800, 4800)
    ventana = ruido_de_voz(1.1, 48000)
    for fin in fines:
        vc.convert(ventana, 4800, end_position=fin)
    assert vc._ej_rmvpe.llamadas == 2 and vc._ej_rmvpe_cola.llamadas == 0


# ── cambio de voz y descartes ────────────────────────────────────────────
@pytest.mark.parametrize("fija", [False, True])
def test_con_voz_comparte_contentvec_y_rmvpe_y_cada_voz_suena_a_si_misma(modelos_falsos, fija):
    disposicion = {"window_len": 48000, "out_len": 4800} if fija else {}
    eco = VoiceConverter(modelos_falsos, modelos_falsos / "eco.onnx", 48000, providers=[CPU],
                         **disposicion)
    tono = eco.con_voz(modelos_falsos / "tono.onnx")
    assert tono._ej_contentvec is eco._ej_contentvec and tono._ej_rmvpe is eco._ej_rmvpe
    assert tono._gpu is eco._gpu and tono._ej_voz is not eco._ej_voz
    ventana = ruido_de_voz(1.0, 48000)
    for _ in range(3):
        salida = eco.convert(ventana, 4800)
        error = np.sqrt(np.mean((salida - ventana[-4800:]) ** 2))
        assert 20 * np.log10(error / np.sqrt(np.mean(ventana[-4800:] ** 2))) < -25.0
        assert np.allclose(tono.convert(ventana, 4800)[480:-480], F0_FALSO, rtol=1e-3)


def test_las_sesiones_descartadas_no_dejan_perfiles(modelos_falsos, monkeypatch, tmp_path):
    """Si preparar las sesiones con grafo falla (aqui se fuerza), se rehace
    sin grafo y las sesiones del intento fallido cierran y borran su perfil."""
    import tempfile

    import doble_infer.model as modelo

    real = modelo.EjecucionFija

    def sin_captura(sesion, ejemplo, id_grafo):
        if id_grafo is not None:
            raise RuntimeError("grafo imposible")
        return real(sesion, ejemplo, None)

    monkeypatch.setattr(tempfile, "tempdir", str(tmp_path))
    monkeypatch.setattr(modelo, "CUDA", CPU)           # que crea que hay CUDA
    monkeypatch.setattr(modelo, "EjecucionFija", sin_captura)
    vc = VoiceConverter(modelos_falsos, modelos_falsos / "eco.onnx", 48000, providers=[CPU],
                        window_len=48000, out_len=4800)
    assert not vc.grafo_cuda and "sin grafo CUDA" in vc.aviso
    assert len(vc.convert(ruido_de_voz(1.0, 48000), 4800)) == 4800
    assert list(tmp_path.iterdir()) == []


def test_una_posicion_0_tras_reiniciar_el_worker_olvida_la_cache(modelos_locales):
    """C++ manda endPosition = 0 en la primera peticion tras reiniciar su
    worker: esa y la siguiente calculan la ventana entera."""
    vc = _local(modelos_locales, True, 52800, 4800)
    ventana = ruido_de_voz(1.1, 48000)
    fin = 52800 + 3840
    for posicion in (fin, fin + 3840, 0, fin + 2 * 3840):
        vc.convert(ventana, 4800, end_position=posicion)
    assert vc._ej_rmvpe.llamadas == 3 and vc._ej_rmvpe_cola.llamadas == 1
