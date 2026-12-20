"""Mide cuanto tarda una conversion segun el tamano de trozo y de contexto.

    python -m doble_infer.bench [--wav voz.wav] [--render salida.wav]

Es la puerta N0 y el barrido de N4 (FR-38): para cada combinacion se simula
el uso en vivo, deslizando la ventana sobre una grabacion de voz, y se anota
la mediana y las colas de la latencia de inferencia con su desglose por etapa.

--render convierte la grabacion entera en trozos de 100 ms con 1 s de
contexto, la escribe en un wav y comprueba objetivamente que la salida no es
silencio ni NaN, que su energia sigue a la de la entrada y que el tono se
conserva. Si oirla suena bien, eso ya no lo decide este script.
"""

import argparse
import sys
from pathlib import Path

import numpy as np
from scipy.io import wavfile

from doble_infer import features as fx
from doble_infer.model import VoiceConverter
from doble_infer.rutas import dir_modelos, dir_voces
from doble_infer.sesiones import memoria_gpu_mb

TROZOS_MS = (40, 60, 80, 100, 150, 200)
CONTEXTOS_S = (0.5, 1.0, 2.0)
CRUCE_MS = 10            # la salida incluye el tramo de crossfade (FR-37)
CALENTAMIENTO = 3
PRUEBA_RENDER = (100, 1.0)


def leer_wav(ruta: Path, tasa: int) -> np.ndarray:
    origen, datos = wavfile.read(ruta)
    if datos.ndim > 1:
        datos = datos.mean(axis=1)
    if np.issubdtype(datos.dtype, np.integer):
        datos = datos / float(np.iinfo(datos.dtype).max)
    return fx.remuestrear(datos.astype(np.float32), origen, tasa)


def medir(vc: VoiceConverter, voz: np.ndarray, trozo_ms: int, contexto_s: float, n: int):
    paso = vc.paso
    trozo = trozo_ms * paso // 10
    salida = (trozo_ms + CRUCE_MS) * paso // 10
    ventana = round(contexto_s * 100) * paso + trozo
    totales, etapas = [], []
    for i in range(CALENTAMIENTO + n):
        inicio = (i * trozo) % max(1, len(voz) - ventana)
        vc.convert(voz[inicio:inicio + ventana], salida)
        if i >= CALENTAMIENTO:
            totales.append(sum(vc.tiempos_ms.values()))
            etapas.append(dict(vc.tiempos_ms))
    t = np.array(totales)
    media_etapas = {k: float(np.mean([e[k] for e in etapas])) for k in etapas[0]}
    return np.percentile(t, 50), np.percentile(t, 95), np.percentile(t, 99), media_etapas


def barrido(vc: VoiceConverter, voz: np.ndarray, repeticiones: int) -> None:
    print(f"{'trozo':>6} {'ctx':>5} {'p50':>7} {'p95':>7} {'p99':>7}  "
          f"{'remues':>6} {'cvec':>6} {'rmvpe':>6} {'voz':>6}  tiempo real")
    for contexto in CONTEXTOS_S:
        for trozo in TROZOS_MS:
            p50, p95, p99, e = medir(vc, voz, trozo, contexto, repeticiones)
            holgura = "si" if p99 < trozo else "NO"
            print(f"{trozo:>4}ms {contexto:>4}s {p50:7.1f} {p95:7.1f} {p99:7.1f}  "
                  f"{e['remuestreo']:6.1f} {e['contentvec']:6.1f} {e['rmvpe']:6.1f} "
                  f"{e['voz']:6.1f}  {holgura}")


def renderizar(vc: VoiceConverter, voz: np.ndarray, destino: Path) -> np.ndarray:
    trozo_ms, contexto_s = PRUEBA_RENDER
    trozo = trozo_ms * vc.paso // 10
    contexto = int(contexto_s * 100) * vc.paso
    entrada = np.concatenate([np.zeros(contexto, np.float32), voz])
    trozos = [vc.convert(entrada[i - contexto:i + trozo], trozo)
              for i in range(contexto, len(entrada) - trozo + 1, trozo)]
    salida = np.concatenate(trozos)
    wavfile.write(destino, vc.host_rate, (np.clip(salida, -1, 1) * 32767).astype(np.int16))
    return salida


def envolvente(x: np.ndarray, tasa: int) -> np.ndarray:
    tramas = len(x) // (tasa // 100)
    return np.sqrt(np.mean(x[: tramas * (tasa // 100)].reshape(tramas, -1) ** 2, axis=1))


def sanidad(vc: VoiceConverter, entrada: np.ndarray, salida: np.ndarray) -> None:
    entrada = entrada[: len(salida)]
    env_in, env_out = envolvente(entrada, vc.host_rate), envolvente(salida, vc.host_rate)
    f0_in = vc._f0(fx.remuestrear(entrada, vc.host_rate, fx.TASA_MODELOS))
    f0_out = vc._f0(fx.remuestrear(salida, vc.host_rate, fx.TASA_MODELOS))
    sonoras = (f0_in > 0) & (f0_out > 0)
    print(f"  finita            : {bool(np.all(np.isfinite(salida)))}")
    print(f"  rms entrada/salida: {np.sqrt(np.mean(entrada**2)):.4f} / "
          f"{np.sqrt(np.mean(salida**2)):.4f}")
    print(f"  correlacion de energia por trama: {np.corrcoef(env_in, env_out)[0, 1]:.3f}")
    print(f"  tramas sonoras en entrada / ambas: {np.mean(f0_in > 0):.0%} / {np.mean(sonoras):.0%}")
    if sonoras.any():
        cents = 1200 * np.log2(f0_out[sonoras] / f0_in[sonoras])
        print(f"  desvio de tono (mediana, cents): {np.median(cents):+.0f}  "
              f"|desvio| < 50 cents en el {np.mean(np.abs(cents) < 50):.0%}")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--modelos", type=Path, default=dir_modelos())
    parser.add_argument("--voz", type=Path, default=dir_voces() / "base48k.onnx")
    parser.add_argument("--wav", type=Path, required=True, help="grabacion de voz de prueba")
    parser.add_argument("--tasa", type=int, default=48000)
    parser.add_argument("--repeticiones", type=int, default=50)
    parser.add_argument("--render", type=Path, help="wav donde escribir la conversion")
    args = parser.parse_args(argv)

    antes = memoria_gpu_mb()
    vc = VoiceConverter(args.modelos, args.voz, args.tasa)
    despues = memoria_gpu_mb()
    print(f"Proveedores reales: {vc.proveedores}")
    if antes is not None and despues is not None:
        print(f"VRAM de la GPU: {antes:.0f} -> {despues:.0f} MiB (+{despues - antes:.0f})")

    voz = leer_wav(args.wav, args.tasa)
    barrido(vc, voz, args.repeticiones)
    if args.render:
        salida = renderizar(vc, voz, args.render)
        print(f"Render: {args.render}")
        sanidad(vc, voz, salida)
    return 0


if __name__ == "__main__":
    sys.exit(main())
