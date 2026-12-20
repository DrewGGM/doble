"""Partir un .onnx en cabecera, grafo y pesos crudos, y volver a montarlo."""

import numpy as np
import onnx
from onnx import helper

from doble_infer.onnx_ligero import ModeloPartido
from doble_infer.sesiones import CPU


def test_montar_sin_tocar_nada_da_el_mismo_modelo(modelos_falsos):
    for nombre in ("eco.onnx", "ruido.onnx", "contentvec.onnx"):
        datos = (modelos_falsos / nombre).read_bytes()
        assert onnx.ModelProto.FromString(ModeloPartido(datos).serializar()) == \
            onnx.ModelProto.FromString(datos)


def test_lee_la_forma_de_un_peso_sin_parsearlo(modelos_falsos):
    partido = ModeloPartido((modelos_falsos / "ruido.onnx").read_bytes())
    assert partido.dims("proyeccion") == [8, 768, 1]
    assert partido.dims("forma_audio") == [3]
    assert partido.dims("no_existe") is None
    assert len(partido.grafo.initializer) == 0          # los pesos no se parsearon


def test_lee_dims_empaquetadas():
    """proto2 escribe dims sin empaquetar, pero el formato admite las dos."""
    nombre = b"w"
    empaquetadas = bytes([1 << 3 | 2, 3, 4, 0x80, 0x01])       # dims = [4, 128]
    tensor = empaquetadas + bytes([8 << 3 | 2, len(nombre)]) + nombre
    grafo = bytes([5 << 3 | 2, len(tensor)]) + tensor
    modelo = bytes([7 << 3 | 2, len(grafo)]) + grafo
    assert ModeloPartido(modelo).dims("w") == [4, 128]


def test_lo_editado_en_el_grafo_llega_al_modelo_montado(modelos_falsos):
    import onnxruntime as ort

    partido = ModeloPartido((modelos_falsos / "eco.onnx").read_bytes())
    partido.grafo.node.append(helper.make_node("Identity", ["audio"], ["copia"]))
    partido.grafo.output.append(helper.make_tensor_value_info("copia", 1, [1, 1, "l"]))
    sesion = ort.InferenceSession(partido.serializar(), providers=[CPU])
    feed = {"phone": np.ones((1, 4, 768), np.float32), "pitch": np.ones((1, 4), np.int64),
            "pitchf": np.ones((1, 4), np.float32), "sid": np.zeros(1, np.int64),
            "frames": np.array([2], np.int64)}
    audio, copia = sesion.run(None, feed)
    assert np.array_equal(audio, copia)
