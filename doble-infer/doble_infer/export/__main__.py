"""Exporta a ONNX los modelos que usa el Modo Identidad.

    python -m doble_infer.export base             ContentVec + voz base de RVC
    python -m doble_infer.export contentvec       solo ContentVec
    python -m doble_infer.export voz MODELO.pth --nombre personaje

`voz` acepta cualquier modelo RVC v2 con F0 entrenado con las herramientas de
RVC (el .pth de inferencia, con "weight" y "config") y lo deja en la
biblioteca de voces. Necesita el extra `export`: uv sync --extra export
"""

import argparse
import sys
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import torch

from doble_infer.export.rvc_sintetizador import SintetizadorEnVivo
from doble_infer.model import CONTENTVEC
from doble_infer.rutas import dir_modelos, dir_voces

OPSET = 17
TRAMAS_EJEMPLO = 200

# configs/v2/48k.json de RVC, en el orden posicional que guardan sus .pth.
# El modelo base preentrenado es un punto de entrenamiento y no lo trae.
CONFIG_BASE_48K = [1025, 36, 192, 192, 768, 2, 6, 3, 0, "1", [3, 7, 11],
                   [[1, 3, 5], [1, 3, 5], [1, 3, 5]], [12, 10, 2, 2], 512,
                   [24, 20, 4, 4], 109, 256, 48000]
TASAS = {"32k": 32000, "40k": 40000, "48k": 48000}


def plegar_weight_norm(pesos: dict) -> dict:
    """w = g · v / ||v||. Acepta el formato viejo (weight_g / weight_v) y el
    de parametrizations (original0 / original1)."""
    plegados = {}
    for clave, valor in pesos.items():
        for sufijo_g, sufijo_v in ((".weight_g", ".weight_v"),
                                   (".parametrizations.weight.original0",
                                    ".parametrizations.weight.original1")):
            if clave.endswith(sufijo_g):
                base = clave[: -len(sufijo_g)]
                v = pesos[base + sufijo_v].float()
                norma = v.norm(dim=tuple(range(1, v.dim())), keepdim=True)
                plegados[base + ".weight"] = v * (valor.float() / norma)
                break
            if clave.endswith(sufijo_v):
                break
        else:
            plegados[clave] = valor.float() if valor.is_floating_point() else valor
    return plegados


def cargar_voz(ruta: Path) -> SintetizadorEnVivo:
    punto = torch.load(ruta, map_location="cpu", weights_only=True)
    if "weight" in punto:
        if punto.get("version", "v1") != "v2" or not punto.get("f0", 1):
            raise ValueError("solo se admiten modelos RVC v2 con F0")
        pesos, config = punto["weight"], list(punto["config"])
    else:
        pesos, config = punto["model"], list(CONFIG_BASE_48K)
    config[-3] = pesos["emb_g.weight"].shape[0]
    config[-1] = TASAS.get(config[-1], config[-1])

    modelo = SintetizadorEnVivo(config)
    pesos = {k: v for k, v in plegar_weight_norm(pesos).items() if not k.startswith("enc_q.")}
    modelo.load_state_dict(pesos, strict=True)
    return modelo.eval()


def entradas_ejemplo(tramas: int, cola: int):
    return (torch.randn(1, tramas, 768),
            torch.randint(1, 255, (1, tramas)),
            torch.rand(1, tramas) * 300 + 80,
            torch.zeros(1, dtype=torch.int64),
            torch.tensor([cola]))


def exportar_voz(modelo: SintetizadorEnVivo, destino: Path) -> None:
    destino.parent.mkdir(parents=True, exist_ok=True)
    with torch.no_grad():
        torch.onnx.export(
            modelo, entradas_ejemplo(TRAMAS_EJEMPLO, 10), str(destino), dynamo=False,
            input_names=["phone", "pitch", "pitchf", "sid", "frames"],
            output_names=["audio"], opset_version=OPSET,
            dynamic_axes={"phone": {1: "tramas"}, "pitch": {1: "tramas"},
                          "pitchf": {1: "tramas"}, "audio": {2: "muestras"}})
    grafo = onnx.load(str(destino))
    for clave, valor in (("sample_rate", str(modelo.tasa)), ("version", "v2"),
                         ("speakers", str(modelo.emb_g.num_embeddings))):
        grafo.metadata_props.add(key=clave, value=valor)
    onnx.save(grafo, str(destino))
    comprobar_voz(destino, modelo.dec.upp)


def comprobar_voz(ruta: Path, upp: int) -> None:
    """El grafo tiene que seguir el tamano de la ventana y de la cola: si el
    trazado hubiera congelado alguna longitud, aqui revienta."""
    sesion = ort.InferenceSession(str(ruta), providers=["CPUExecutionProvider"])
    nombres = [e.name for e in sesion.get_inputs()]
    for tramas, cola in ((60, 12), (150, 30), (TRAMAS_EJEMPLO, 10), (40, 40)):
        feed = dict(zip(nombres, (t.numpy() for t in entradas_ejemplo(tramas, cola)), strict=True))
        audio = sesion.run(None, feed)[0]
        if audio.shape != (1, 1, cola * upp) or not np.all(np.isfinite(audio)):
            raise RuntimeError(f"salida incorrecta {audio.shape} con {tramas}/{cola} tramas")
    print(f"  ok  {ruta}")


class _ContentVec(torch.nn.Module):
    def __init__(self, hubert):
        super().__init__()
        self.hubert = hubert

    def forward(self, source):
        # RVC v2 usa la salida de la capa 12 sin proyeccion final: la ultima
        # capa oculta de HuBERT base, 768 dimensiones.
        return self.hubert(source).last_hidden_state


def exportar_contentvec(origen: Path, destino: Path) -> None:
    from transformers import HubertModel

    hubert = HubertModel.from_pretrained(
        origen, attn_implementation="eager", dtype=torch.float32).eval()
    envoltura = _ContentVec(hubert)
    ejemplo = torch.randn(1, 16000) * 0.1
    with torch.no_grad():
        referencia = envoltura(ejemplo).numpy()
        torch.onnx.export(envoltura, (ejemplo,), str(destino), dynamo=False,
                          input_names=["source"], output_names=["features"],
                          opset_version=OPSET,
                          dynamic_axes={"source": {1: "muestras"}, "features": {1: "tramas"}})
    sesion = ort.InferenceSession(str(destino), providers=["CPUExecutionProvider"])
    obtenido = sesion.run(None, {"source": ejemplo.numpy()})[0]
    error = float(np.max(np.abs(obtenido - referencia)))
    if error > 1e-3:
        raise RuntimeError(f"ContentVec en ONNX se aparta de torch: {error:.2e}")
    print(f"  ok  {destino}  (error maximo frente a torch {error:.1e})")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("que", choices=["base", "contentvec", "voz"])
    parser.add_argument("pth", type=Path, nargs="?", help="modelo RVC v2 (.pth)")
    parser.add_argument("--nombre", help="nombre de la voz en la biblioteca")
    parser.add_argument("--modelos", type=Path, default=dir_modelos())
    parser.add_argument("--voces", type=Path, default=dir_voces())
    args = parser.parse_args(argv)

    if args.que in ("base", "contentvec"):
        exportar_contentvec(args.modelos / "origen" / "hubert_base", args.modelos / CONTENTVEC)
    if args.que == "base":
        modelo = cargar_voz(args.modelos / "origen" / "f0G48k.pth")
        exportar_voz(modelo, args.voces / "base48k.onnx")
    if args.que == "voz":
        if not args.pth or not args.nombre:
            parser.error("voz necesita el .pth y --nombre")
        if Path(args.nombre).name != args.nombre or args.nombre == "..":
            parser.error("--nombre es un nombre, no una ruta: la voz va a la biblioteca")
        exportar_voz(cargar_voz(args.pth), args.voces / f"{args.nombre}.onnx")
    return 0


if __name__ == "__main__":
    sys.exit(main())
