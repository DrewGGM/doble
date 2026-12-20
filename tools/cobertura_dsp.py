"""Cobertura de ramas del nucleo DSP frente a los umbrales del blueprint (5.1).

Lee el resumen de `llvm-cov export -summary-only` y falla si src/dsp/ entero
queda por debajo del 85 % de ramas o SafetyLimiter por debajo del 95 %.

    python tools/cobertura_dsp.py resumen.json
"""

import json
import sys
from pathlib import PurePath

UMBRAL_DSP = 85.0
UMBRAL_LIMITADOR = 95.0


def ramas(archivos):
    cubiertas = sum(a["summary"]["branches"]["covered"] for a in archivos)
    total = sum(a["summary"]["branches"]["count"] for a in archivos)
    return cubiertas, total


def porcentaje(cubiertas, total):
    return 100.0 * cubiertas / total if total else 100.0


def main(ruta):
    with open(ruta, encoding="utf-8") as f:
        archivos = json.load(f)["data"][0]["files"]
    dsp = [a for a in archivos if PurePath(a["filename"]).parent.name == "dsp"]
    if not dsp:
        sys.exit("el resumen no trae ningun archivo de src/dsp/")

    for a in sorted(dsp, key=lambda a: a["filename"]):
        c, t = ramas([a])
        print(f"{PurePath(a['filename']).name:24} {c:4}/{t:<4} ramas  {porcentaje(c, t):6.2f} %")

    total = porcentaje(*ramas(dsp))
    limitador = porcentaje(*ramas([a for a in dsp if "SafetyLimiter" in a["filename"]]))
    print(f"{'src/dsp/':24} {total:.2f} % (umbral {UMBRAL_DSP} %)")
    print(f"{'SafetyLimiter':24} {limitador:.2f} % (umbral {UMBRAL_LIMITADOR} %)")
    if total < UMBRAL_DSP or limitador < UMBRAL_LIMITADOR:
        sys.exit("cobertura de ramas por debajo del umbral del blueprint")


if __name__ == "__main__":
    main(sys.argv[1])
