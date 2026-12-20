"""Donde viven los modelos en disco. Nunca dentro del repositorio."""

import os
from pathlib import Path


def _base() -> Path:
    appdata = os.environ.get("APPDATA")
    return Path(appdata) / "Doble" if appdata else Path.home() / ".doble"


def dir_modelos() -> Path:
    """Modelos compartidos por todas las voces: ContentVec y RMVPE."""
    return _base() / "modelos"


def dir_voces() -> Path:
    """Biblioteca de voces: un .onnx por personaje (FR-39). Es la misma
    carpeta que lista el plugin (IdentityController::getVoicesDirectory)."""
    return _base() / "voces"
