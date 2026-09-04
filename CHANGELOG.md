# Changelog

Formato basado en [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/).

## [No publicado]

### Añadido — 2026-09-04 · andamiaje de M1
- Blueprint completo: PRD con 31 requisitos funcionales, 5 ADRs, plan de 8 hitos.
- Build system CMake con targets Standalone y VST3 desde un único `AudioProcessor`.
- Núcleo `mv_core` aislado de JUCE salvo `juce_dsp`, testeable sin tarjeta de sonido.
- Layout de parámetros (`ParameterLayout`) con los 6 parámetros del PRD más pánico.
- UI mínima con codificación de color fuente/filtro.
- Suite de tests con Catch2 y la trampa de asignaciones `ScopedAllocationTrap`.
- CI de Windows: configurar, compilar, testear, empaquetar.
- Guía de ruteo de audio y protocolo de medición de latencia para M0.
- Cuaderno de acústica (`dsp-notes.md`) con los experimentos de cada milestone.

### Estado conocido
- **Nada de este código ha sido compilado todavía.** Primera tarea de M0.
- `StftEngine`, `SafetyLimiter` y `VoiceEngine` son stubs. Sus tests están **en rojo** a
  propósito: es el punto de partida de TDD que exige el blueprint.
- `SpectralEnvelope`, `PhaseVocoder`, `PitchDetector` y `BreathGenerator` son sólo interfaces.
- `pluginval` está comentado en la CI hasta que el motor haga algo (M2).

### Cambiado
- ADR-001 enmendado: se descarta Pamplejuce como punto de partida a favor de un CMake propio.
  Razón en `docs/02-ADRs.md`.
