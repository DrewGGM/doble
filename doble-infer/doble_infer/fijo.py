"""Ejecucion con formas fijas: IO binding y, en CUDA, grafos capturados.

En el proceso en vivo la ventana y la salida no cambian nunca de longitud
(las fija la disposicion del plugin). Eso permite dos cosas:

  · Entradas y salida en buffers propios que no se mueven (IO binding): cada
    llamada copia el audio encima y ya, sin reservar ni liberar memoria.
  · Grafos CUDA: cada forma se captura una vez (EjecucionFija.capturar, en
    el hilo que va a servir) y luego se reproduce de un golpe. Sin esto,
    ONNX Runtime lanza uno a uno cientos de kernels pequenos y el coste por
    llamada lo pone la CPU, no la GPU (medido en la RTX 5060: RMVPE 29.5 ->
    9.3 ms, sintetizador 20 -> 5 ms).

Un grafo CUDA exige que todos los nodos esten en CUDA. El sintetizador
exportado no lo cumple tal cual: recorta la cola con la entrada `frames`, y
eso obliga a calcular formas en CPU. Aqui se reescribe en memoria con
`frames` como constante. Ademas un grafo reproducido congela el generador
aleatorio: cada trozo recibiria exactamente el mismo ruido. Los dos
RandomNormalLike pasan a ser entradas que se rellenan con ruido nuevo en cada
llamada.
"""

import threading
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
from onnx import TensorProto, helper, numpy_helper

from doble_infer.onnx_ligero import DimsDePeso, ModeloPartido

# Tramas que el flujo ve delante de la cola. Tiene que coincidir con el
# sintetizador exportado (export/rvc_sintetizador.py lo importa de aqui).
CONTEXTO_FLOW = 24
RUIDO_LATENTE = "ruido_latente"
RUIDO_FUENTE = "ruido_fuente"


def opciones_ejecucion(id_grafo: int | None) -> ort.RunOptions:
    """Opciones de ejecucion para un grafo dado; -1, ejecucion normal sin
    capturar ni reproducir."""
    opciones = ort.RunOptions()
    if id_grafo is not None:
        opciones.add_run_config_entry("gpu_graph_id", str(id_grafo))
    return opciones


class EjecucionFija:
    """Una sesion ejecutada siempre con la misma forma de entrada.

    La construccion hace una ejecucion normal (gpu_graph_id=-1): calienta
    cuDNN, reserva memoria y da la forma de salida. Puede hacerse en el hilo
    de carga mientras otra voz sigue sirviendo.

    Con id_grafo (solo CUDA) hay que llamar despues a capturar() desde el
    hilo que va a servir. ONNX Runtime guarda el grafo por hilo (contexto por
    hilo del proveedor CUDA, medido en 1.32): capturado en el hilo de carga,
    la primera llamada del hilo principal lo volveria a capturar en pleno
    servicio. Por eso llamar sin haber capturado en este hilo es un error y
    no una captura silenciosa. Sin id_grafo es IO binding sin mas: el mismo
    camino de codigo, que es el que prueba la CI.
    """

    def __init__(self, sesion: ort.InferenceSession, ejemplo: dict[str, np.ndarray],
                 id_grafo: int | None):
        dispositivo = "cpu" if id_grafo is None else "cuda"
        self._sesion = sesion
        self._io = sesion.io_binding()
        self._entradas: dict[str, ort.OrtValue] = {}
        self._formas: dict[str, tuple[tuple[int, ...], np.dtype]] = {}
        for nombre, valor in ejemplo.items():
            valor = np.ascontiguousarray(valor)
            buffer = ort.OrtValue.ortvalue_from_numpy(valor, dispositivo, 0)
            self._io.bind_ortvalue_input(nombre, buffer)
            self._entradas[nombre] = buffer
            self._formas[nombre] = (valor.shape, valor.dtype)

        salida = sesion.get_outputs()[0].name
        self._io.bind_output(salida, dispositivo)
        sesion.run_with_iobinding(self._io, opciones_ejecucion(None if id_grafo is None else -1))
        forma = self._io.get_outputs()[0].shape()
        self._salida = ort.OrtValue.ortvalue_from_shape_and_type(
            forma, np.float32, dispositivo, 0)
        self._io.clear_binding_outputs()
        self._io.bind_ortvalue_output(salida, self._salida)
        self.id_grafo = id_grafo
        self._opciones = opciones_ejecucion(id_grafo)
        self._hilo: int | None = None      # donde se capturo el grafo

    @property
    def pendiente(self) -> bool:
        """True si este hilo tiene que capturar antes de poder ejecutar."""
        return self.id_grafo is not None and self._hilo != threading.get_ident()

    def capturar(self) -> None:
        """Captura el grafo en el hilo que llama. La primera ejecucion con el
        identificador hace las ejecuciones normales que pida ONNX Runtime,
        captura y reproduce; las entradas siguen siendo las del calentamiento."""
        if self.pendiente:
            self._sesion.run_with_iobinding(self._io, self._opciones)
            self._hilo = threading.get_ident()

    def __call__(self, feed: dict[str, np.ndarray]) -> np.ndarray:
        if self.pendiente:
            raise RuntimeError("grafo CUDA sin capturar en este hilo: falta capturar()")
        for nombre, valor in feed.items():
            forma, tipo = self._formas[nombre]
            valor = np.ascontiguousarray(valor, dtype=tipo)
            if valor.shape != forma:
                raise ValueError(f"{nombre}: forma {valor.shape}, la fijada es {forma}")
            self._entradas[nombre].update_inplace(valor)
        self._sesion.run_with_iobinding(self._io, self._opciones)
        return np.array(self._salida.numpy(), copy=True)


def _canales_latentes(grafo: onnx.GraphProto, ruido: onnx.NodeProto,
                      dims_de: DimsDePeso) -> int:
    """Canales del latente. El ruido se genera con la forma de la media, que
    sale de partir en dos (media, escala) la salida de una Conv."""
    origen = {salida: nodo for nodo in grafo.node for salida in nodo.output}
    particion = origen.get(ruido.input[0])
    proyeccion = origen.get(particion.input[0]) if particion is not None else None
    dims = None
    if particion is not None and particion.op_type == "Split" and proyeccion is not None \
            and proyeccion.op_type == "Conv":
        dims = dims_de(proyeccion.input[1])
    if not dims:
        raise ValueError(f"{ruido.name}: no se reconoce de donde sale el latente")
    return dims[0] // len(particion.output)


def fijar_voz(ruta: Path, tramas: int,
              cola: int) -> tuple[bytes, dict[str, tuple[int, ...]], int]:
    """El sintetizador con `cola` constante y el ruido como entradas.
    Devuelve el modelo serializado, la forma de cada entrada de ruido y la
    tasa del modelo (de sus metadatos). Los pesos no se parsean (ver
    onnx_ligero.py): no se para el bucle en vivo mientras tanto."""
    modelo = ModeloPartido(Path(ruta).read_bytes())
    meta = {p.key: p.value for p in modelo.modelo.metadata_props}
    grafo = modelo.grafo
    frames = [e for e in grafo.input if e.name == "frames"]
    if "sample_rate" not in meta or not frames:
        raise ValueError("no es un sintetizador exportado por doble_infer.export")
    tasa_modelo = int(meta["sample_rate"])
    grafo.input.remove(frames[0])
    grafo.initializer.append(numpy_helper.from_array(np.array([cola], np.int64), "frames"))

    formas: dict[str, tuple[int, ...]] = {}
    for nodo in [n for n in grafo.node if n.op_type == "RandomNormalLike"]:
        atributos = {a.name: helper.get_attribute_value(a) for a in nodo.attribute}
        if atributos.get("mean", 0.0) != 0.0 or atributos.get("scale", 1.0) != 1.0:
            raise ValueError(f"{nodo.name}: ruido que no es normal estandar")
        if "/m_source/" in nodo.name:       # excitacion NSF, a la tasa del modelo
            nombre, forma = RUIDO_FUENTE, (1, cola * (tasa_modelo // 100), 1)
        else:                               # latente del flujo
            nombre = RUIDO_LATENTE
            canales = _canales_latentes(grafo, nodo, modelo.dims)
            forma = (1, canales, min(cola + CONTEXTO_FLOW, tramas))
        if nombre in formas:
            raise ValueError(f"{nodo.name}: dos fuentes de ruido del mismo tipo")
        formas[nombre] = forma
        nodo.op_type = "Identity"
        del nodo.attribute[:]
        nodo.input[:] = [nombre]
        grafo.input.append(helper.make_tensor_value_info(nombre, TensorProto.FLOAT, list(forma)))
    return modelo.serializar(), formas, tasa_modelo
