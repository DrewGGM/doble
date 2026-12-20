"""El contrato binario de C++ y el de Python son el mismo.

Lee las constantes de src/neural/SharedMemoryLayout.h y las compara con las
de shm.py: un desplazamiento cambiado en un solo lado rompe el puente sin que
ningun otro test lo note, porque cada lado se prueba contra si mismo.
"""

import re
from pathlib import Path

import pytest

from doble_infer import shm

CABECERA = Path(__file__).resolve().parents[2] / "src" / "neural" / "SharedMemoryLayout.h"

# nombre en C++ -> valor en shm.py
EQUIVALENCIAS = {
    "kMagic": shm.MAGIA,
    "kVersion": shm.VERSION,
    "kSlots": shm.RANURAS,
    "kHeaderBytes": shm.BYTES_CABECERA,
    "kSlotHeaderBytes": shm.BYTES_CABECERA_RANURA,
    "kVoicePathBytes": shm.BYTES_RUTA_VOZ,
    "kStatusBytes": shm.BYTES_MENSAJE,
    "magic": shm.MAGIC,
    "version": shm.VERSION_OFF,
    "hostRate": shm.HOST_RATE,
    "maxWindow": shm.MAX_WINDOW,
    "maxResult": shm.MAX_RESULT,
    "requestSeq": shm.REQUEST_SEQ,
    "responseSeq": shm.RESPONSE_SEQ,
    "heartbeat": shm.HEARTBEAT,
    "state": shm.STATE,
    "provider": shm.PROVIDER,
    "vramMiB": shm.VRAM_MIB,
    "modelRate": shm.MODEL_RATE,
    "loadedVoiceSerial": shm.LOADED_VOICE_SERIAL,
    "statusMessage": shm.STATUS_MESSAGE,
    "voiceSerial": shm.VOICE_SERIAL,
    "shutdown": shm.SHUTDOWN,
    "generation": shm.GENERATION,
    "voicePath": shm.VOICE_PATH,
    "slotSeq": shm.SLOT_SEQ,
    "slotLength": shm.SLOT_LENGTH,
    "slotOutLength": shm.SLOT_OUT_LENGTH,
    "slotPitch": shm.SLOT_PITCH,
    "slotInferMicros": shm.SLOT_INFER_MICROS,
    "slotEndPosition": shm.SLOT_END_POSITION,
}


def constantes_cpp() -> dict[str, int]:
    texto = CABECERA.read_text(encoding="utf-8")
    patron = re.compile(r"inline constexpr \w+ (\w+) = (0x[0-9A-Fa-f]+|\d+);")
    return {nombre: int(valor, 0) for nombre, valor in patron.findall(texto)}


def test_cada_constante_de_cpp_tiene_su_espejo_en_python():
    assert set(constantes_cpp()) == set(EQUIVALENCIAS)


@pytest.mark.parametrize("nombre", sorted(EQUIVALENCIAS))
def test_la_constante_vale_lo_mismo_en_los_dos_lados(nombre):
    assert constantes_cpp()[nombre] == EQUIVALENCIAS[nombre]

