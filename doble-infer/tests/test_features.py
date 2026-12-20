import numpy as np
import pytest

from doble_infer import features as fx


@pytest.mark.parametrize("tasa", [44100, 48000])
@pytest.mark.parametrize("tramas", [1, 7, 100, 250])
def test_remuestreo_conserva_las_tramas_de_10_ms(tasa, tramas):
    x = np.zeros(tramas * tasa // 100, np.float32)
    a16 = fx.remuestrear(x, tasa, fx.TASA_MODELOS)
    assert len(a16) == tramas * fx.SALTO_F0
    assert len(fx.remuestrear(a16, fx.TASA_MODELOS, tasa)) == len(x)


@pytest.mark.parametrize("fase", [0.0, 0.7, 1.57])
def test_remuestreo_no_atenua_el_final_de_la_ventana(fase):
    """Rellenando con ceros, una ventana que acaba en un pico de 0.5 pierde
    hasta 0.33 en sus ultimas muestras: justo las mas recientes."""
    tasa = 48000
    t = np.arange(tasa) / tasa
    x = (0.5 * np.sin(2 * np.pi * 300 * t + fase)).astype(np.float32)
    ida_y_vuelta = fx.remuestrear(fx.remuestrear(x, tasa, 16000), 16000, tasa)
    assert np.max(np.abs(ida_y_vuelta[-480:] - x[-480:])) < 0.05


def test_filtros_mel_cubren_30_a_8000_hz():
    filtros = fx.filtros_mel()
    assert filtros.shape == (fx.BANDAS_MEL, fx.N_FFT_MEL // 2 + 1)
    assert np.all(filtros >= 0)
    assert np.all(filtros.sum(axis=1) > 0)          # ninguna banda vacia
    hz_por_bin = fx.TASA_MODELOS / fx.N_FFT_MEL
    assert filtros[:, : int(fx.FMIN_MEL // hz_por_bin)].sum() == 0
    assert filtros[:, int(fx.FMAX_MEL / hz_por_bin) + 1:].sum() == 0


def test_log_mel_da_una_trama_cada_10_ms_mas_una():
    audio = np.random.default_rng(0).standard_normal(16000).astype(np.float32) * 0.1
    mel = fx.log_mel(audio, fx.filtros_mel())
    assert mel.shape == (128, 16000 // 160 + 1)
    assert np.all(np.isfinite(mel))
    silencio = fx.log_mel(np.zeros(1600, np.float32), fx.filtros_mel())
    assert np.allclose(silencio, np.log(fx.SUELO_MEL))


def test_relleno_rmvpe_a_multiplo_de_32():
    for tramas in (1, 31, 32, 33, 101):
        mel = np.ones((128, tramas), np.float32)
        relleno = fx.rellenar_tramas_rmvpe(mel)
        assert relleno.shape[1] % 32 == 0 and relleno.shape[1] >= tramas
        assert np.all(relleno[:, tramas:] == 0)


def test_decodificar_f0_lee_el_bin_del_pico():
    saliencia = np.zeros((3, 360), np.float32)
    saliencia[0, 100] = 0.9                        # pico limpio
    saliencia[1, 200] = 0.02                       # por debajo del umbral
    saliencia[2, 50:53] = [0.5, 1.0, 0.5]          # pico ancho y simetrico
    f0 = fx.decodificar_f0(saliencia)
    assert f0[0] == pytest.approx(10 * 2 ** ((20 * 100 + 1997.3794084376191) / 1200), rel=1e-5)
    assert f0[1] == 0.0
    assert f0[2] == pytest.approx(10 * 2 ** ((20 * 51 + 1997.3794084376191) / 1200), rel=1e-5)


def test_desplazar_f0_por_semitonos():
    f0 = np.array([0.0, 110.0, 220.0], np.float32)
    assert np.allclose(fx.desplazar_f0(f0, 12.0), [0.0, 220.0, 440.0])
    assert np.allclose(fx.desplazar_f0(f0, -12.0), [0.0, 55.0, 110.0])


def test_coarse_proyecta_el_rango_de_rvc_en_1_a_255():
    coarse = fx.f0_a_coarse(np.array([0.0, fx.F0_MIN, 200.0, fx.F0_MAX, 5000.0]))
    assert coarse.dtype == np.int64
    assert coarse.tolist()[0] == 1 and coarse.tolist()[1] == 1
    assert coarse[3] == 255 and coarse[4] == 255
    assert 1 < coarse[2] < 255
    graves_a_agudos = fx.f0_a_coarse(np.linspace(60.0, 1000.0, 50))
    assert np.all(np.diff(graves_a_agudos) >= 0)
