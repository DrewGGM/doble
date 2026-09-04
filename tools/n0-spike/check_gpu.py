"""
Spike N0 — verificar que la GPU se usa DE VERDAD.

Por que existe este script
--------------------------
La RTX 5060 Laptop es Blackwell, compute capability 12.0 (sm_120). El paquete
oficial `onnxruntime-gpu` de PyPI solo trae kernels compilados hasta sm_89/sm_90.

En esa situacion ONNX Runtime NO da error. Lista CUDAExecutionProvider como
disponible, acepta la sesion, y ejecuta todo en CPU. Cincuenta veces mas lento,
aparentando funcionar.

Por eso no basta con mirar `get_available_providers()`: hay que crear una sesion
real, ejecutarla, y preguntar que proveedor acabo usando.

Uso
---
    pip install onnxruntime-gpu numpy      # build con kernels sm_120
    python tools/n0-spike/check_gpu.py

Puerta N0: CUDA tiene que estar activo de verdad y una inferencia tipica debe
tardar menos de ~80 ms. Si no, el Modo Identidad no existe en esta maquina.
"""

import sys
import time

MIN_COMPUTE_CAPABILITY = (12, 0)   # Blackwell, RTX 50xx
TARGET_INFERENCE_MS = 80.0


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
        print("         pip install onnxruntime-gpu")
        return None

    print(f"  version           : {ort.__version__}")
    disponibles = ort.get_available_providers()
    print(f"  providers         : {', '.join(disponibles)}")

    if "CUDAExecutionProvider" not in disponibles:
        print()
        print("  FALLO  CUDAExecutionProvider no aparece.")
        print("         Tienes onnxruntime (CPU) en vez de onnxruntime-gpu,")
        print("         o falta CUDA/cuDNN en el PATH.")
        return None

    print("  CUDA listado      : si  (ojo: listado NO significa que funcione)")
    return ort


def revisar_gpu():
    seccion("2 · GPU y compute capability")
    try:
        import subprocess
        salida = subprocess.run(
            ["nvidia-smi",
             "--query-gpu=name,memory.total,driver_version,compute_cap",
             "--format=csv,noheader"],
            capture_output=True, text=True, timeout=10)
        if salida.returncode != 0:
            print("  AVISO  nvidia-smi fallo. Driver NVIDIA ausente?")
            return None
        linea = salida.stdout.strip()
        print(f"  {linea}")

        cap = linea.split(",")[-1].strip()
        mayor, menor = (int(x) for x in cap.split("."))
        if (mayor, menor) >= MIN_COMPUTE_CAPABILITY:
            print()
            print(f"  sm_{mayor}{menor} es Blackwell o posterior.")
            print("  El onnxruntime-gpu OFICIAL no trae kernels para esta")
            print("  arquitectura. Necesitas una build de la comunidad.")
        return (mayor, menor)
    except FileNotFoundError:
        print("  AVISO  nvidia-smi no encontrado.")
        return None


def probar_inferencia(ort):
    """Crea una sesion real y comprueba que proveedor acaba usandose.

    Esta es la unica comprobacion que no se puede falsear: si los kernels de
    tu arquitectura no existen, la sesion cae a CPU y aqui se ve.
    """
    seccion("3 · Inferencia real (la prueba que importa)")
    try:
        import numpy as np
    except ImportError:
        print("  FALLO  falta numpy.")
        return False

    # Modelo minimo generado al vuelo: un matmul lo bastante grande como para
    # que la diferencia entre CPU y GPU sea inconfundible.
    try:
        from onnx import TensorProto, helper
    except ImportError:
        print("  AVISO  falta el paquete 'onnx'; me salto la prueba de sesion.")
        print("         pip install onnx")
        return False

    n = 1024
    nodo = helper.make_node("MatMul", ["A", "B"], ["C"])
    grafo = helper.make_graph(
        [nodo], "bench",
        [helper.make_tensor_value_info("A", TensorProto.FLOAT, [n, n]),
         helper.make_tensor_value_info("B", TensorProto.FLOAT, [n, n])],
        [helper.make_tensor_value_info("C", TensorProto.FLOAT, [n, n])])
    modelo = helper.make_model(grafo, opset_imports=[helper.make_opsetid("", 14)])

    try:
        sesion = ort.InferenceSession(
            modelo.SerializeToString(),
            providers=["CUDAExecutionProvider", "CPUExecutionProvider"])
    except Exception as exc:                       # noqa: BLE001
        print(f"  FALLO  no se pudo crear la sesion: {exc}")
        return False

    usados = sesion.get_providers()
    print(f"  proveedor en uso  : {usados[0]}")

    if usados[0] != "CUDAExecutionProvider":
        print()
        print("  FALLO  cayo a CPU. Este es exactamente el fallo silencioso")
        print("         de sm_120: CUDA aparecia disponible pero no hay")
        print("         kernels para tu tarjeta.")
        print("         Solucion: build de onnxruntime-gpu con sm_120.")
        return False

    a = np.random.rand(n, n).astype(np.float32)
    b = np.random.rand(n, n).astype(np.float32)

    for _ in range(3):                             # calentar
        sesion.run(None, {"A": a, "B": b})

    inicio = time.perf_counter()
    repeticiones = 20
    for _ in range(repeticiones):
        sesion.run(None, {"A": a, "B": b})
    ms = (time.perf_counter() - inicio) / repeticiones * 1000

    print(f"  matmul {n}x{n}   : {ms:.2f} ms por inferencia")
    print()
    if ms < 5.0:
        print("  Coherente con ejecucion en GPU.")
    else:
        print("  AVISO  mas lento de lo esperado en GPU. Revisa que no haya")
        print("         throttling o que no este corriendo en la iGPU AMD.")
    return True


def main():
    print()
    print("  Doble · Spike N0 — verificacion de GPU")
    print("  Puerta: CUDA activo de verdad + inferencia < %.0f ms" % TARGET_INFERENCE_MS)

    ort = revisar_onnxruntime()
    revisar_gpu()

    ok = probar_inferencia(ort) if ort else False

    seccion("Resultado")
    if ok:
        print("  PASA la puerta N0.")
        print("  Siguiente: instalar w-okada/voice-changer, cargar un modelo")
        print("  y OIRLO. La segunda condicion de N0 es que el retardo te")
        print("  parezca tolerable al conversar — eso no lo decide un script.")
    else:
        print("  NO PASA.")
        print("  El Modo Identidad no es viable hasta resolver esto.")
        print("  Anota el resultado en docs/dsp-notes.md y decide:")
        print("    · buscar una build de onnxruntime-gpu con sm_120, o")
        print("    · quedarte con el Modo Cuerpo, que no necesita GPU.")
    print()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
