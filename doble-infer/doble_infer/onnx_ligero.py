"""Leer y reescribir un .onnx sin parsear sus pesos.

onnx.load y SerializeToString recorren los 100+ MB del modelo dentro de
protobuf, con el GIL tomado: en un cambio de voz eso paraba el bucle en vivo
~140 ms (medido). Aqui se recorre solo el formato de cable: los pesos
(GraphProto.initializer) se quedan como bytes intactos, y lo que se parsea y
se edita con onnx es la cabecera del modelo y el grafo sin pesos, unos cientos
de KB. Al volver a montar, protobuf acepta los campos en cualquier orden.
"""

from collections.abc import Callable, Iterator

import onnx

GRAFO = 7               # ModelProto.graph
PESO = 5                # GraphProto.initializer
DIMS, NOMBRE = 1, 8     # TensorProto.dims, TensorProto.name
_VARINT, _FIJO64, _BYTES, _FIJO32 = 0, 1, 2, 5


def _varint(datos: memoryview, i: int) -> tuple[int, int]:
    valor = desplazamiento = 0
    while True:
        byte = datos[i]
        i += 1
        valor |= (byte & 0x7F) << desplazamiento
        if byte < 0x80:
            return valor, i
        desplazamiento += 7


def _codificar_varint(valor: int) -> bytes:
    salida = bytearray()
    while True:
        byte, valor = valor & 0x7F, valor >> 7
        salida.append(byte | (0x80 if valor else 0))
        if not valor:
            return bytes(salida)


def _campos(datos: memoryview, i: int, fin: int) -> Iterator[tuple[int, int, int, int, int]]:
    """(numero, tipo, inicio del campo, inicio del valor, fin) de cada campo."""
    while i < fin:
        inicio = i
        clave, i = _varint(datos, i)
        numero, tipo = clave >> 3, clave & 7
        if tipo == _VARINT:
            _, final = _varint(datos, i)
        elif tipo == _FIJO64:
            final = i + 8
        elif tipo == _BYTES:
            largo, i = _varint(datos, i)
            final = i + largo
        elif tipo == _FIJO32:
            final = i + 4
        else:
            raise ValueError("protobuf con grupos: no es un modelo onnx")
        yield numero, tipo, inicio, i, final
        i = final


class ModeloPartido:
    """Un modelo con la cabecera y el grafo parseados y los pesos en crudo."""

    def __init__(self, datos: bytes):
        self._datos = memoryview(datos)
        resto_modelo, resto_grafo, self._pesos = [], [], []
        grafo = None
        for numero, _, inicio, valor, fin in _campos(self._datos, 0, len(datos)):
            if numero == GRAFO:
                grafo = (valor, fin)
            else:
                resto_modelo.append(self._datos[inicio:fin])
        if grafo is None:
            raise ValueError("el modelo no tiene grafo")
        for numero, _, inicio, valor, fin in _campos(self._datos, *grafo):
            if numero == PESO:
                self._pesos.append((inicio, valor, fin))
            else:
                resto_grafo.append(self._datos[inicio:fin])
        self.modelo = onnx.ModelProto.FromString(b"".join(resto_modelo))
        self.grafo = onnx.GraphProto.FromString(b"".join(resto_grafo))

    def dims(self, nombre: str) -> list[int] | None:
        """Forma del peso `nombre` sin leer sus datos; None si no existe."""
        for _, valor, fin in self._pesos:
            dims, encontrado = [], None
            for numero, tipo, _, v, f in _campos(self._datos, valor, fin):
                if numero == NOMBRE:
                    encontrado = bytes(self._datos[v:f]).decode("utf-8")
                elif numero == DIMS and tipo == _BYTES:
                    while v < f:
                        dim, v = _varint(self._datos, v)
                        dims.append(dim)
                elif numero == DIMS:
                    dims.append(_varint(self._datos, v)[0])
            if encontrado == nombre:
                return dims
        return None

    def serializar(self) -> bytes:
        """El modelo con la cabecera y el grafo editados y los pesos tal cual."""
        grafo = self.grafo.SerializeToString()
        pesos = [self._datos[inicio:fin] for inicio, _, fin in self._pesos]
        largo = len(grafo) + sum(len(p) for p in pesos)
        clave = _codificar_varint(GRAFO << 3 | _BYTES)
        return b"".join([self.modelo.SerializeToString(), clave, _codificar_varint(largo),
                         grafo, *pesos])


DimsDePeso = Callable[[str], list[int] | None]
