"""Descarga los pesos de los modelos, verificados por SHA-256.

Es el UNICO modulo de doble-infer que abre una conexion de red, y solo cuando
lo ejecutas a mano. El proceso en vivo no descarga nada (blueprint §4.3).

Origen: huggingface.co/lj1995/VoiceConversionWebUI, licencia MIT, fijado a un
commit concreto para que los hashes no cambien bajo los pies.

    uv run python -m doble_infer.fetch [--destino DIR]
"""

import argparse
import hashlib
import sys
import urllib.request
from pathlib import Path

from doble_infer.rutas import dir_modelos

REPO = "lj1995/VoiceConversionWebUI"
REVISION = "e6d0c1a17da07c33557852f9dfa2bd44cc75737d"
BLOQUE = 1 << 20
PLAZO_S = 60                    # sin datos en este tiempo, la descarga se da por caida

# ruta en el repo -> (ruta local relativa, sha256, bytes). RMVPE ya viene en
# ONNX y se usa tal cual; el resto es materia prima para doble_infer.export.
ARCHIVOS = {
    "hubert_base/config.json": (
        "origen/hubert_base/config.json",
        "0346950779dfb7f9316fa74ed846e2b8a22a08eedfdc5387b73f327cb1a4a7cf", 1492),
    "hubert_base/pytorch_model.bin": (
        "origen/hubert_base/pytorch_model.bin",
        "cc8c20f4b90a520757260197a3ff2505705a7adbd20ad9eeaa4e1a9b38442ef5", 189206711),
    "pretrained_v2/f0G48k.pth": (
        "origen/f0G48k.pth",
        "b5d51f589cc3632d4eae36a315b4179397695042edc01d15312e1bddc2b764a4", 75465569),
    "rmvpe.onnx": (
        "rmvpe.onnx",
        "5370e71ac80af8b4b7c793d27efd51fd8bf962de3a7ede0766dac0befa3660fd", 361688443),
}


def sha256_de(ruta: Path) -> str:
    resumen = hashlib.sha256()
    with ruta.open("rb") as f:
        while bloque := f.read(BLOQUE):
            resumen.update(bloque)
    return resumen.hexdigest()


def descargar(ruta_repo: str, carpeta: Path) -> None:
    relativa, esperado, tamano = ARCHIVOS[ruta_repo]
    destino = carpeta / relativa
    if destino.exists() and sha256_de(destino) == esperado:
        print(f"  ya esta   {ruta_repo}")
        return

    destino.parent.mkdir(parents=True, exist_ok=True)
    url = f"https://huggingface.co/{REPO}/resolve/{REVISION}/{ruta_repo}"
    parcial = destino.with_suffix(destino.suffix + ".part")
    resumen = hashlib.sha256()
    print(f"  bajando   {ruta_repo} ({tamano / 1e6:.0f} MB)")
    try:
        with urllib.request.urlopen(url, timeout=PLAZO_S) as respuesta, parcial.open("wb") as f:
            while bloque := respuesta.read(BLOQUE):
                resumen.update(bloque)
                f.write(bloque)
    except OSError:
        parcial.unlink(missing_ok=True)
        raise

    if resumen.hexdigest() != esperado:
        parcial.unlink()
        raise RuntimeError(f"SHA-256 no coincide en {ruta_repo}; descarga descartada")
    parcial.replace(destino)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--destino", type=Path, default=dir_modelos(),
                        help="carpeta de modelos (por defecto %%APPDATA%%/Doble/modelos)")
    args = parser.parse_args(argv)

    print(f"Destino: {args.destino}")
    for ruta_repo in ARCHIVOS:
        descargar(ruta_repo, args.destino)
    print("Listo. Siguiente paso: python -m doble_infer.export base")
    return 0


if __name__ == "__main__":
    sys.exit(main())
