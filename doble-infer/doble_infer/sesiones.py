"""Sesiones de ONNX Runtime y la comprobacion de que la GPU se usa de verdad.

Un onnxruntime-gpu sin kernels para la tarjeta, o sin las DLL de cuDNN, crea
la sesion con CUDAExecutionProvider "activo" y luego ejecuta en CPU sin avisar
(FR-40). La unica fuente fiable es el perfil: dice que proveedor ejecuto cada
nodo. Cada sesion se crea perfilando, se ejecuta una vez para calentar y se
cierra el perfil; a partir de ahi corre sin coste extra.
"""

import itertools
import json
import os
import tempfile
from collections import defaultdict
from pathlib import Path

import onnxruntime as ort

CUDA = "CUDAExecutionProvider"
CPU = "CPUExecutionProvider"
_DLL_CARGADAS = False


def proveedores_por_defecto() -> list[str]:
    disponibles = ort.get_available_providers()
    return [CUDA, CPU] if CUDA in disponibles else [CPU]


def _cargar_dll_cuda() -> None:
    """Carga CUDA y cuDNN desde los paquetes nvidia-* de pip, una vez."""
    global _DLL_CARGADAS
    if not _DLL_CARGADAS and hasattr(ort, "preload_dlls"):
        ort.preload_dlls()
    _DLL_CARGADAS = True


_perfiles = itertools.count()


def crear_sesion(modelo: Path | bytes, proveedores: list[str],
                 dimensiones: dict[str, int] | None = None,
                 grafo_cuda: bool = False) -> ort.InferenceSession:
    """`dimensiones` fija ejes con nombre: con todas las formas conocidas el
    optimizador pliega los calculos de forma y no queda ningun nodo en CPU,
    que es lo que exige un grafo CUDA. Si algun nodo no cabe en CUDA, ONNX
    Runtime rechaza la sesion en vez de ejecutar a medias."""
    if CUDA in proveedores:
        _cargar_dll_cuda()
    opciones = ort.SessionOptions()
    opciones.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
    opciones.log_severity_level = 3
    opciones.enable_profiling = True
    # ONNX Runtime sólo añade la fecha al segundo: dos sesiones (o dos
    # instancias del plugin) creadas en el mismo segundo compartirían archivo.
    opciones.profile_file_prefix = os.path.join(
        tempfile.gettempdir(), f"doble_perfil_{os.getpid()}_{next(_perfiles)}")
    for nombre, valor in (dimensiones or {}).items():
        opciones.add_free_dimension_override_by_name(nombre, valor)
    if grafo_cuda and CUDA in proveedores:
        # Con 0, la captura hace una sola ejecucion normal previa (la que
        # ONNX Runtime necesita para reservar memoria) en vez de 2: el
        # calentamiento con gpu_graph_id=-1 ya eligio los algoritmos de cuDNN.
        opciones_cuda = {"enable_cuda_graph": "1", "min_num_runs_before_cuda_graph_capture": "0"}
        proveedores = [(CUDA, opciones_cuda) if p == CUDA else p for p in proveedores]
    origen = str(modelo) if isinstance(modelo, Path) else modelo
    return ort.InferenceSession(origen, opciones, providers=proveedores)


def cerrar_perfil(sesion: ort.InferenceSession) -> str:
    """Termina el perfilado y devuelve el proveedor que acumulo mas tiempo de
    nodo. Borra el archivo de perfil: no queda nada en disco."""
    ruta = sesion.end_profiling()
    try:
        with open(ruta, encoding="utf-8") as f:
            eventos = json.load(f)
    finally:
        os.remove(ruta)

    tiempo = defaultdict(int)
    for evento in eventos:
        proveedor = evento.get("args", {}).get("provider")
        if evento.get("cat") == "Node" and proveedor:
            tiempo[proveedor] += int(evento.get("dur", 0))
    return max(tiempo, key=tiempo.get) if tiempo else CPU


def descartar(sesion: ort.InferenceSession) -> None:
    """Una sesion que no se va a usar: cierra su perfil y lo borra, para no
    dejar nada en %TEMP%."""
    try:
        ruta = sesion.end_profiling()
    except Exception:           # noqa: BLE001 — sesion a medio crear o ya cerrada
        return
    if ruta and os.path.exists(ruta):
        os.remove(ruta)


def nombres(sesion: ort.InferenceSession) -> tuple[list[str], str]:
    return [e.name for e in sesion.get_inputs()], sesion.get_outputs()[0].name


def memoria_gpu_mb() -> float | None:
    """Memoria en uso de la GPU 0, en MiB. En Windows (WDDM) el driver no
    desglosa por proceso: la huella de un modelo se mide como diferencia
    antes y despues de cargarlo."""
    try:
        import pynvml
        pynvml.nvmlInit()
        try:
            disp = pynvml.nvmlDeviceGetHandleByIndex(0)
            return pynvml.nvmlDeviceGetMemoryInfo(disp).used / 2**20
        finally:
            pynvml.nvmlShutdown()
    except Exception:          # noqa: BLE001 — sin NVML no hay dato, no es un fallo
        return None
