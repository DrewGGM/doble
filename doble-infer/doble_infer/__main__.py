"""Punto de entrada del proceso que lanza el plugin.

    python -m doble_infer serve --shm NOMBRE [--modelos DIR] [--padre PID]
"""

import argparse
import sys
from pathlib import Path

from doble_infer.rutas import dir_modelos


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(prog="doble_infer", description=__doc__.splitlines()[0])
    ordenes = parser.add_subparsers(dest="orden", required=True)
    serve = ordenes.add_parser("serve", help="atender al plugin por memoria compartida")
    serve.add_argument("--shm", required=True, help="nombre de la region que creo el plugin")
    serve.add_argument("--modelos", type=Path, default=dir_modelos())
    serve.add_argument("--padre", type=int,
                       help="PID del proceso del plugin: si muere, doble-infer sale")
    args = parser.parse_args(argv)

    # Lo primero, antes de importar onnxruntime y onnx (segundos): si el
    # plugin muere mientras tanto, el handle ya esta abierto y se nota.
    from doble_infer.shm import Padre
    padre = Padre(args.padre) if args.padre else None

    from doble_infer.servidor import servir
    return servir(args.shm, args.modelos, padre)


if __name__ == "__main__":
    sys.exit(main())
