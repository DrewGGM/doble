"""Modelos ONNX diminutos que imitan la interfaz de los reales.

Permiten probar toda la contabilidad de VoiceConverter (remuestreo, tramas,
recorte de la cola, tono) sin GPU y sin descargar nada:

  · ContentVec falso: cada vector de 20 ms lleva dentro, tal cual, las 320
    muestras que cubre. El "contenido" es el propio audio.
  · RMVPE falso: saliencia constante con el pico en un bin conocido.
  · Voz falsa "eco": reconstruye el audio a 16 kHz a partir de esos vectores.
    Si la conversion esta bien alineada, devuelve la cola de la entrada.
  · Voz falsa "tono": devuelve el F0 que recibe, para comprobar FR-42.
  · RMVPE falso "local": la saliencia de cada trama depende solo de su mel.
    Con el, el F0 por cola + cache tiene que coincidir con recalcularlo todo.
  · Voz falsa "ruido": los dos RandomNormalLike del sintetizador real, con
    el mismo origen (latente partido de una Conv, fuente NSF), y la salida
    es el ruido tal cual. Para probar la reescritura de fijo.py.
"""

import numpy as np
import onnx
import pytest
from onnx import TensorProto, helper, numpy_helper

from doble_infer.model import CONTENTVEC, RMVPE

BIN_TONO = 100
SALIENCIA_PICO = 0.9


def _guardar(nodos, entradas, salidas, iniciales, ruta, meta=None):
    grafo = helper.make_graph(nodos, ruta.stem, entradas, salidas, iniciales)
    modelo = helper.make_model(grafo, opset_imports=[helper.make_opsetid("", 17)])
    modelo.ir_version = 8
    for clave, valor in (meta or {}).items():
        modelo.metadata_props.add(key=clave, value=valor)
    onnx.checker.check_model(modelo)
    onnx.save(modelo, ruta)


def _const(nombre, valor):
    return numpy_helper.from_array(np.asarray(valor), nombre)


def contentvec_falso(ruta):
    pesos = np.zeros((768, 1, 400), np.float32)
    pesos[np.arange(320), 0, np.arange(320)] = 1.0
    nodos = [
        helper.make_node("Unsqueeze", ["source", "eje1"], ["x"]),
        helper.make_node("Conv", ["x", "w"], ["y"], strides=[320]),
        helper.make_node("Transpose", ["y"], ["features"], perm=[0, 2, 1]),
    ]
    _guardar(nodos,
             [helper.make_tensor_value_info("source", TensorProto.FLOAT, [1, "n"])],
             [helper.make_tensor_value_info("features", TensorProto.FLOAT, [1, "t", 768])],
             [_const("w", pesos), _const("eje1", np.array([1], np.int64))], ruta)


def rmvpe_falso(ruta):
    pico = np.zeros(360, np.float32)
    pico[BIN_TONO] = SALIENCIA_PICO
    nodos = [
        helper.make_node("Transpose", ["input"], ["mel_t"], perm=[0, 2, 1]),
        helper.make_node("MatMul", ["mel_t", "ceros"], ["base"]),
        helper.make_node("Add", ["base", "pico"], ["output"]),
    ]
    _guardar(nodos,
             [helper.make_tensor_value_info("input", TensorProto.FLOAT, [1, 128, "t"])],
             [helper.make_tensor_value_info("output", TensorProto.FLOAT, [1, "t", 360])],
             [_const("ceros", np.zeros((128, 360), np.float32)), _const("pico", pico)], ruta)


def rmvpe_local(ruta):
    pesos = (0.01 * np.random.default_rng(3).standard_normal((128, 360))).astype(np.float32)
    nodos = [
        helper.make_node("Transpose", ["input"], ["mel_t"], perm=[0, 2, 1]),
        helper.make_node("MatMul", ["mel_t", "pesos"], ["logitos"]),
        helper.make_node("Sigmoid", ["logitos"], ["output"]),
    ]
    _guardar(nodos,
             [helper.make_tensor_value_info("input", TensorProto.FLOAT, [1, 128, "t"])],
             [helper.make_tensor_value_info("output", TensorProto.FLOAT, [1, "t", 360])],
             [_const("pesos", pesos)], ruta)


def _entradas_voz():
    return [
        helper.make_tensor_value_info("phone", TensorProto.FLOAT, [1, "t", 768]),
        helper.make_tensor_value_info("pitch", TensorProto.INT64, [1, "t"]),
        helper.make_tensor_value_info("pitchf", TensorProto.FLOAT, [1, "t"]),
        helper.make_tensor_value_info("sid", TensorProto.INT64, [1]),
        helper.make_tensor_value_info("frames", TensorProto.INT64, [1]),
    ]


def _nodos_cola(tensor, eje):
    """Recorta las ultimas `frames` tramas de `tensor` sobre `eje`."""
    return [
        helper.make_node("Shape", [tensor], ["forma"]),
        helper.make_node("Gather", ["forma", "idx_t"], ["total"]),
        helper.make_node("Sub", ["total", "frames"], ["inicio"]),
        helper.make_node("Slice", [tensor, "inicio", "total", eje], ["cola"]),
    ]


def voz_eco(ruta):
    nodos = _nodos_cola("phone", "eje1") + [
        helper.make_node("Slice", ["cola", "c0", "c160", "eje2"], ["primera"]),
        helper.make_node("Slice", ["cola", "c160", "c320", "eje2"], ["segunda"]),
        helper.make_node("Squeeze", ["inicio"], ["inicio_e"]),
        helper.make_node("Squeeze", ["total"], ["total_e"]),
        helper.make_node("Range", ["inicio_e", "total_e", "uno"], ["indices"]),
        helper.make_node("Mod", ["indices", "dos"], ["paridad"]),
        helper.make_node("Equal", ["paridad", "cero"], ["par"]),
        helper.make_node("Unsqueeze", ["par", "ejes02"], ["par3"]),
        helper.make_node("Where", ["par3", "primera", "segunda"], ["tramas"]),
        helper.make_node("Reshape", ["tramas", "forma_audio"], ["audio"]),
    ]
    iniciales = [_const(n, np.array(v, np.int64)) for n, v in (
        ("idx_t", [1]), ("eje1", [1]), ("eje2", [2]), ("c0", [0]), ("c160", [160]),
        ("c320", [320]), ("ejes02", [0, 2]), ("forma_audio", [1, 1, -1]))]
    iniciales += [_const(n, np.array(v, np.int64)) for n, v in (
        ("uno", 1), ("dos", 2), ("cero", 0))]
    _guardar(nodos, _entradas_voz(),
             [helper.make_tensor_value_info("audio", TensorProto.FLOAT, [1, 1, "l"])],
             iniciales, ruta, {"sample_rate": "16000", "version": "v2"})


def voz_tono(ruta):
    nodos = _nodos_cola("pitchf", "eje1") + [
        helper.make_node("Unsqueeze", ["cola", "eje2"], ["cola3"]),
        helper.make_node("Expand", ["cola3", "forma_rep"], ["rep"]),
        helper.make_node("Reshape", ["rep", "forma_audio"], ["audio"]),
    ]
    iniciales = [_const(n, np.array(v, np.int64)) for n, v in (
        ("idx_t", [1]), ("eje1", [1]), ("eje2", [2]), ("forma_rep", [1, 1, 160]),
        ("forma_audio", [1, 1, -1]))]
    _guardar(nodos, _entradas_voz(),
             [helper.make_tensor_value_info("audio", TensorProto.FLOAT, [1, 1, "l"])],
             iniciales, ruta, {"sample_rate": "16000", "version": "v2"})


CANALES_LATENTES = 4


def voz_ruido(ruta):
    proyeccion = np.ones((2 * CANALES_LATENTES, 768, 1), np.float32)
    nodos = [
        helper.make_node("Transpose", ["phone"], ["phone_t"], perm=[0, 2, 1]),
        helper.make_node("Conv", ["phone_t", "proyeccion"], ["/proj/Conv_output_0"],
                         name="/proj/Conv"),
        helper.make_node("Split", ["/proj/Conv_output_0"], ["media", "escala"], axis=1),
        helper.make_node("RandomNormalLike", ["media"], ["ruido_l"], name="/RandomNormalLike"),
    ] + _nodos_cola("pitchf", "eje1") + [
        helper.make_node("Unsqueeze", ["cola", "eje2"], ["cola3"]),
        helper.make_node("Expand", ["cola3", "forma_rep"], ["rep"]),
        helper.make_node("Reshape", ["rep", "forma_fuente"], ["seno"]),
        helper.make_node("RandomNormalLike", ["seno"], ["ruido_f"],
                         name="/dec/m_source/RandomNormalLike"),
        helper.make_node("Reshape", ["ruido_f", "forma_audio"], ["plano_f"]),
        helper.make_node("Reshape", ["ruido_l", "forma_audio"], ["plano_l"]),
        helper.make_node("Concat", ["plano_f", "plano_l"], ["audio"], axis=2),
    ]
    iniciales = [_const("proyeccion", proyeccion)] + [
        _const(n, np.array(v, np.int64)) for n, v in (
            ("idx_t", [1]), ("eje1", [1]), ("eje2", [2]), ("forma_rep", [1, 1, 160]),
            ("forma_fuente", [1, -1, 1]), ("forma_audio", [1, 1, -1]))]
    _guardar(nodos, _entradas_voz(),
             [helper.make_tensor_value_info("audio", TensorProto.FLOAT, [1, 1, "l"])],
             iniciales, ruta, {"sample_rate": "16000", "version": "v2"})


@pytest.fixture(scope="session")
def modelos_falsos(tmp_path_factory):
    carpeta = tmp_path_factory.mktemp("modelos")
    contentvec_falso(carpeta / CONTENTVEC)
    rmvpe_falso(carpeta / RMVPE)
    voz_eco(carpeta / "eco.onnx")
    voz_tono(carpeta / "tono.onnx")
    voz_ruido(carpeta / "ruido.onnx")
    return carpeta


@pytest.fixture(scope="session")
def modelos_locales(tmp_path_factory):
    """Como modelos_falsos pero con el RMVPE local."""
    carpeta = tmp_path_factory.mktemp("modelos_locales")
    contentvec_falso(carpeta / CONTENTVEC)
    rmvpe_local(carpeta / RMVPE)
    voz_tono(carpeta / "tono.onnx")
    return carpeta
