"""Cache de F0 por trama absoluta de 10 ms.

Cada peticion del plugin trae la posicion absoluta del final de su ventana.
La trama i de una ventana de `tramas` tramas que acaba en la trama absoluta
`final` es la absoluta final - tramas + i. Con eso, el F0 de lo ya visto se
reutiliza de la llamada anterior y RMVPE solo se ejecuta sobre la cola.

RMVPE (U-Net + GRU bidireccional) ve toda su entrada, asi que una trama
calculada en el borde derecho, sin futuro, es provisional: se recalculan las
ultimas PROVISIONALES_F0 de la llamada anterior. La cola que se le pasa lleva
CONTEXTO_F0 tramas a la izquierda que no se usan. Medido contra el F0 de la
grabacion entera, esto acierta tanto o mas que recalcular la ventana.
"""

import numpy as np

from doble_infer import features as fx

PROVISIONALES_F0 = 4
CONTEXTO_F0 = 16


def tramas_cola_rmvpe(tramas_salida: int) -> int:
    """Tramas de la cola que se le pasa a RMVPE: lo nuevo, lo provisional y
    el contexto, redondeado al multiplo de 32 que exige la U-Net."""
    minimo = tramas_salida + PROVISIONALES_F0 + CONTEXTO_F0
    return fx.MULTIPLO_TRAMAS_RMVPE * -(-minimo // fx.MULTIPLO_TRAMAS_RMVPE)


class CacheF0:
    """El F0 de la ultima ventana y la trama absoluta en que empieza."""

    def __init__(self):
        self._inicio = 0
        self._f0: np.ndarray | None = None

    def olvidar(self) -> None:
        self._f0 = None

    def desde(self, final: int, tramas: int, cola: int) -> int | None:
        """Primera trama de la ventana que hay que sacar de la cola de RMVPE,
        o None si no encaja y hay que calcular la ventana entera: no hay
        nada guardado, la posicion fue hacia atras o el hueco desde la
        llamada anterior no cabe en la cola."""
        if self._f0 is None or cola >= tramas:
            return None
        inicio = final - tramas
        previo_final = self._inicio + len(self._f0)
        recalcular = max(previo_final - PROVISIONALES_F0, inicio)
        fiable = final - cola + CONTEXTO_F0
        if self._inicio <= inicio and previo_final <= final and recalcular >= fiable:
            return recalcular - inicio
        return None

    def combinar(self, final: int, tramas: int, desde: int, nuevas: np.ndarray) -> np.ndarray:
        """Lo guardado hasta `desde` y, de ahi al final, la cola nueva
        (`nuevas` cubre las ultimas len(nuevas) tramas de la ventana)."""
        salto = final - tramas - self._inicio
        f0 = np.empty(tramas, np.float32)
        f0[:desde] = self._f0[salto:salto + desde]
        f0[desde:] = nuevas[len(nuevas) - (tramas - desde):]
        return f0

    def guardar(self, final: int, f0: np.ndarray) -> None:
        self._inicio = final - len(f0)
        self._f0 = f0
