"""
Spike N0 — verificar que la GPU se usa DE VERDAD.

Por que existe este script
--------------------------
La RTX 5060 Laptop es Blackwell, compute capability 12.0 (sm_120). Un build de
onnxruntime-gpu sin kernels para esa arquitectura (los anteriores a CUDA 12.8)
NO da error: lista CUDAExecutionProvider como disponible, acepta la sesion, y
ejecuta en CPU. Mucho mas lento, aparentando funcionar.

Medido el 2026-12-19: el onnxruntime-gpu 1.32.0 oficial de PyPI (CUDA 13) con
los extras [cuda,cudnn] ejecuta en sm_120 sin builds de la comunidad. El script
se mantiene como guarda: una actualizacion o un entorno mal montado pueden
volver a caer a CPU en silencio.

Por eso no basta con mirar `get_available_providers()` ni `get_providers()`:
el script perfila una sesion real y lee en el perfil que proveedor ejecuto
cada nodo.

Uso
---
    pip install "onnxruntime-gpu[cuda,cudnn]" numpy onnx
    python tools/n0-spike/check_gpu.py

Puerta N0: CUDA tiene que estar activo de verdad (esto lo comprueba el script)
y la cadena RVC completa debe tardar menos de ~80 ms (eso lo mide
`python -m doble_infer.bench`). Si no, el Modo Identidad no existe en esta
maquina.
"""

import json
import os
import subprocess
import sys
import tempfile
import time

MIN_COMPUTE_CAPABILITY = (12, 0)   # Blackwell, RTX 50xx
MATMUL_N = 1024
REPETICIONES = 20


def seccion(titulo):
    print()
    print("=" * 62)
    print(titulo)
    print("=" * 62)


def revisar_onnxruntime():
    seccion("1 · onnxruntime")
    try:
        import onnxruntime as ort
    except ImportError:
        print("  FALLO  onnxruntime no esta instalado.")
        print('         pip install "onnxruntime-gpu[cuda,cudnn]"')
        return None

    # Carga las DLL de CUDA y cuDNN instaladas como paquetes de pip. Sin esto,
    # el proveedor CUDA solo las encuentra si hay un CUDA Toolkit en el PATH.
    if hasattr(ort, "preload_dlls"):
        ort.preload_dlls()

    print(f"  version           : {ort.__version__}")
    disponibles = ort.get_available_providers()
    print(f"  providers         : {', '.join(disponibles)}")

    if "CUDAExecutionProvider" not in disponibles:
        print()
        print("  FALLO  CUDAExecutionProvider no aparece.")
        print("         Tienes onnxruntime (CPU) en vez de onnxruntime-gpu,")
        print("         o faltan los extras [cuda,cudnn].")
        return None

    print("  CUDA listado      : si  (ojo: listado NO significa que funcione)")
    return ort


def revisar_gpu():
    seccion("2 · GPU y compute capability")
    try:
        salida = subprocess.run(
            ["nvidia-smi",
             "--query-gpu=name,memory.total,driver_version,compute_cap",
             "--format=csv,noheader"],
            capture_output=True, text=True, timeout=10)
    except (FileNotFoundError, subprocess.TimeoutExpired):
        print("  AVISO  nvidia-smi no encontrado o no responde.")
        return None
    if salida.returncode != 0:
        print("  AVISO  nvidia-smi fallo. Driver NVIDIA ausente?")
        return None

    linea = salida.stdout.strip().splitlines()[0]
    print(f"  {linea}")
    try:
        mayor, menor = (int(x) for x in linea.split(",")[-1].strip().split("."))
    except ValueError:
        print("  AVISO  nvidia-smi no dio la compute capability.")
        return None
    if (mayor, menor) >= MIN_COMPUTE_CAPABILITY:
        print()
        print(f"  sm_{mayor}{menor} es Blackwell o posterior: hace falta un")
        print("  onnxruntime-gpu compilado con CUDA 12.8 o superior.")
    return (mayor, menor)


def modelo_matmul():
    """Un matmul lo bastante grande como para que CPU y GPU no se confundan."""
    from onnx import TensorProto, helper

    n = MATMUL_N
    nodo = helper.make_node("MatMul", ["A", "B"], ["C"], name="matmul_prueba")
    grafo = helper.make_graph(
        [nodo], "bench",
        [helper.make_tensor_value_info("A", TensorProto.FLOAT, [n, n]),
         helper.make_tensor_value_info("B", TensorProto.FLOAT, [n, n])],
        [helper.make_tensor_value_info("C", TensorProto.FLOAT, [n, n])])
    modelo = helper.make_model(grafo, opset_imports=[helper.make_opsetid("", 14)])
    return modelo.SerializeToString()


def proveedor_del_perfil(ruta_perfil, nombre_nodo):
    """Lee en el perfil JSON que proveedor ejecuto el nodo de verdad."""
    with open(ruta_perfil, encoding="utf-8") as f:
        eventos = json.load(f)
    for evento in eventos:
        args = evento.get("args", {})
        es_el_nodo = evento.get("cat") == "Node" and evento.get("name", "").startswith(nombre_nodo)
        if es_el_nodo and "provider" in args:
            return args["provider"]
    return None


def proveedor_real(ort, modelo, entradas):
    """Ejecuta una vez con perfilado y devuelve el proveedor del MatMul."""
    opciones = ort.SessionOptions()
    opciones.enable_profiling = True
    with tempfile.TemporaryDirectory() as carpeta:
        opciones.profile_file_prefix = os.path.join(carpeta, "doble_n0")
        sesion = ort.InferenceSession(
            modelo, opciones,
            providers=["CUDAExecutionProvider", "CPUExecutionProvider"])
        sesion.run(None, entradas)
        ruta = sesion.end_profiling()
        proveedor = proveedor_del_perfil(ruta, "matmul_prueba")
        del sesion
        os.remove(ruta)
    return proveedor


def cronometrar(sesion, entradas):
    for _ in range(3):                              # calentar
        sesion.run(None, entradas)
    inicio = time.perf_counter()
    for _ in range(REPETICIONES):
        sesion.run(None, entradas)
    return (time.perf_counter() - inicio) / REPETICIONES * 1000


def probar_inferencia(ort):
    seccion("3 · Inferencia real (la prueba que importa)")
    try:
        import numpy as np
        modelo = modelo_matmul()
    except ImportError:
        print("  FALLO  faltan numpy u onnx.  pip install numpy onnx")
        return False

    n = MATMUL_N
    entradas = {"A": np.random.rand(n, n).astype(np.float32),
                "B": np.random.rand(n, n).astype(np.float32)}

    proveedor = proveedor_real(ort, modelo, entradas)
    print(f"  proveedor real    : {proveedor}  (leido del perfil del nodo)")
    if proveedor != "CUDAExecutionProvider":
        print()
        print("  FALLO  el nodo se ejecuto fuera de la GPU. CUDA aparecia")
        print("         disponible pero no hay kernels para tu tarjeta o")
        print("         faltan las DLL de CUDA/cuDNN.")
        return False

    gpu = ort.InferenceSession(
        modelo, providers=["CUDAExecutionProvider", "CPUExecutionProvider"])
    cpu = ort.InferenceSession(modelo, providers=["CPUExecutionProvider"])
    ms_gpu = cronometrar(gpu, entradas)
    ms_cpu = cronometrar(cpu, entradas)

    print(f"  matmul {n}x{n} GPU : {ms_gpu:.2f} ms por inferencia")
    print(f"  matmul {n}x{n} CPU : {ms_cpu:.2f} ms por inferencia")
    print(f"  aceleracion       : {ms_cpu / ms_gpu:.1f}x")
    if ms_gpu >= ms_cpu:
        print()
        print("  AVISO  la GPU no gana a la CPU. Revisa que no haya throttling")
        print("         o que no este corriendo en la iGPU AMD.")
    return True


def main():
    print()
    print("  Doble · Spike N0 — verificacion de GPU")
    print("  Puerta: CUDA activo de verdad (la cadena RVC < 80 ms la mide doble_infer.bench)")

    ort = revisar_onnxruntime()
    revisar_gpu()

    ok = probar_inferencia(ort) if ort else False

    seccion("Resultado")
    if ok:
        print("  PASA la parte de GPU de la puerta N0.")
        print("  Falta la segunda condicion: oir la conversion y decidir si el")
        print("  retardo es tolerable al conversar. Eso no lo decide un script.")
    else:
        print("  NO PASA.")
        print("  El Modo Identidad no es viable hasta resolver esto.")
        print("  Anota el resultado en docs/dsp-notes.md y decide:")
        print("    · instalar onnxruntime-gpu[cuda,cudnn] con CUDA >= 12.8, o")
        print("    · quedarte con el Modo Cuerpo, que no necesita GPU.")
    print()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
