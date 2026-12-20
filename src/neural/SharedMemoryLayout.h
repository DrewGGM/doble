#pragma once

#include <cstddef>
#include <cstdint>

/**
    El contrato binario con doble-infer (FR-33). Su espejo en Python es
    doble-infer/doble_infer/shm.py: cualquier cambio aquí va allí en el mismo
    commit y sube kVersion.

    Una región de memoria compartida con nombre, sin red ni disco:

      [cabecera 4096 B] [kSlots ranuras de petición] [kSlots ranuras de respuesta]

    Petición n → ranura n % kSlots. Quien escribe pone la marca de la ranura
    a 0, copia los datos y escribe la marca n al final; quien lee comprueba la
    marca antes y después de copiar. Dos eventos con nombre ("-req", "-resp")
    despiertan al otro lado. Todos los campos son little-endian.

    Antes de cada lanzamiento C++ sube `generation`; doble-infer la lee al
    abrir la región y la lleva en los 32 bits altos de cada latido. Un
    intérprete anterior que aún no ha muerto late con la suya, y su latido no
    pasa por el del nuevo.
*/
namespace mv::shm
{
inline constexpr uint32_t kMagic = 0x314C4244; // "DBL1"
inline constexpr uint32_t kVersion = 2;
inline constexpr int kSlots = 4;
inline constexpr size_t kHeaderBytes = 4096;
inline constexpr size_t kSlotHeaderBytes = 64;
inline constexpr size_t kVoicePathBytes = 1024;
inline constexpr size_t kStatusBytes = 512;

/** Lo que dice doble-infer de sí mismo (campo state). */
enum class InferState : uint8_t
{
    starting = 0,
    loading = 1,
    ready = 2,
    failed = 3,
};

/** Proveedor de ONNX Runtime que de verdad ejecutó la inferencia (FR-40). */
enum class Provider : uint8_t
{
    unknown = 0,
    cuda = 1,
    cpu = 2,
};

namespace offset
{
// Los escribe C++ al crear la región.
inline constexpr size_t magic = 0;
inline constexpr size_t version = 4;
inline constexpr size_t hostRate = 8;
inline constexpr size_t maxWindow = 12;
inline constexpr size_t maxResult = 16;

// Secuencias publicadas: C++ escribe requestSeq, Python responseSeq.
inline constexpr size_t requestSeq = 24;
inline constexpr size_t responseSeq = 32;

// Estado de doble-infer (lo escribe Python). heartbeat: generación << 32 | cuenta.
inline constexpr size_t heartbeat = 40;
inline constexpr size_t state = 48;
inline constexpr size_t provider = 52;
inline constexpr size_t vramMiB = 56;
inline constexpr size_t modelRate = 60;
inline constexpr size_t loadedVoiceSerial = 64;
inline constexpr size_t statusMessage = 1152;

// Órdenes de C++.
inline constexpr size_t voiceSerial = 68;
inline constexpr size_t shutdown = 72;
inline constexpr size_t generation = 76; // sube antes de cada lanzamiento
inline constexpr size_t voicePath = 128;

// Cabecera de cada ranura.
inline constexpr size_t slotSeq = 0;
inline constexpr size_t slotLength = 8;       // muestras de la ventana o del resultado
inline constexpr size_t slotOutLength = 12;   // petición: muestras que se esperan de vuelta
inline constexpr size_t slotPitch = 16;       // petición: semitonos previos a la inferencia (FR-42)
inline constexpr size_t slotInferMicros = 16; // respuesta: lo que tardó la inferencia
inline constexpr size_t slotEndPosition = 24; // petición: posición absoluta del final de la ventana
} // namespace offset

/** Cada ranura ocupa un múltiplo de 64 bytes: así las marcas de 64 bits de
    todas las ranuras quedan alineadas (y en su propia línea de caché) aunque
    el número de muestras sea impar, como pasa a 44.1 kHz. */
constexpr size_t slotBytes (uint32_t samples) noexcept
{
    constexpr size_t kAlign = 64;
    return ((kSlotHeaderBytes + samples * sizeof (float) + kAlign - 1) / kAlign) * kAlign;
}

constexpr size_t requestSlotOffset (int slot, uint32_t maxWindow) noexcept
{
    return kHeaderBytes + static_cast<size_t> (slot) * slotBytes (maxWindow);
}

constexpr size_t responseSlotOffset (int slot, uint32_t maxWindow, uint32_t maxResult) noexcept
{
    return requestSlotOffset (kSlots, maxWindow)
           + static_cast<size_t> (slot) * slotBytes (maxResult);
}

constexpr size_t totalBytes (uint32_t maxWindow, uint32_t maxResult) noexcept
{
    return responseSlotOffset (kSlots, maxWindow, maxResult);
}
} // namespace mv::shm
