# Sintetizador RVC v2 (VITS + HiFi-GAN con fuente NSF) para inferencia en
# vivo. Adaptado de Retrieval-based-Voice-Conversion-WebUI, etiqueta 20240604,
# infer/lib/infer_pack/models_onnx.py y models.py. Licencia MIT, mismo aviso
# de copyright que rvc_capas.py.
#
# Lo que cambia respecto al original es la envoltura de exportacion: recibe
# cuantas tramas del final hay que sintetizar y recorta ANTES del
# decodificador. El codificador de texto sigue viendo todo el contexto; el
# flujo, el contexto y un margen de 24 tramas; el decodificador, solo la cola.
# Es lo que hace que el coste escale con el trozo nuevo y no con el contexto.

import math

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

from doble_infer.export.rvc_capas import (
    PENDIENTE_LRELU,
    Encoder,
    ResBlock1,
    ResBlock2,
    ResidualCouplingBlock,
)
from doble_infer.fijo import CONTEXTO_FLOW

ESCALA_RUIDO = 0.66666
AMPLITUD_SENO = 0.1
RUIDO_SONORO = 0.003


class TextEncoder768(nn.Module):
    def __init__(self, salida, ocultos, filtros, n_heads, n_layers, kernel):
        super().__init__()
        self.ocultos = ocultos
        self.salida = salida
        self.emb_phone = nn.Linear(768, ocultos)
        self.emb_pitch = nn.Embedding(256, ocultos)
        self.encoder = Encoder(ocultos, filtros, n_heads, n_layers, kernel)
        self.proj = nn.Conv1d(ocultos, salida * 2, 1)

    def forward(self, phone, pitch):
        x = (self.emb_phone(phone) + self.emb_pitch(pitch)) * math.sqrt(self.ocultos)
        x = F.leaky_relu(x, PENDIENTE_LRELU).transpose(1, -1)
        return self.encoder(x)


class SourceModuleHnNSF(nn.Module):
    """Excitacion: un seno a F0 en tramos sonoros, ruido en los sordos."""

    def __init__(self, tasa, upp):
        super().__init__()
        self.tasa = tasa
        self.upp = upp
        self.l_linear = nn.Linear(1, 1)

    def forward(self, f0):
        f0 = f0.unsqueeze(-1)                                   # [b, T, 1]
        paso = torch.arange(1, self.upp + 1, dtype=f0.dtype)
        rad = f0 / self.tasa * paso                             # [b, T, upp]
        acumulado = torch.fmod(rad[:, :-1, -1:] + 0.5, 1.0) - 0.5
        acumulado = torch.fmod(acumulado.cumsum(dim=1), 1.0)
        rad = (rad + F.pad(acumulado, (0, 0, 1, 0))).reshape(f0.shape[0], -1, 1)
        seno = torch.sin(2 * np.pi * rad) * AMPLITUD_SENO

        sonoro = (f0 > 0).to(f0.dtype).transpose(2, 1)
        sonoro = F.interpolate(sonoro, scale_factor=float(self.upp), mode="nearest")
        sonoro = sonoro.transpose(2, 1)
        amplitud_ruido = sonoro * RUIDO_SONORO + (1 - sonoro) * AMPLITUD_SENO / 3
        seno = seno * sonoro + amplitud_ruido * torch.randn_like(seno)
        return torch.tanh(self.l_linear(seno)).transpose(1, 2)


class GeneratorNSF(nn.Module):
    def __init__(self, entrada, resblock, rk, rd, ur, uic, uk, gin_channels, tasa):
        super().__init__()
        self.num_kernels = len(rk)
        self.upp = int(np.prod(ur))
        self.m_source = SourceModuleHnNSF(tasa, self.upp)
        self.conv_pre = nn.Conv1d(entrada, uic, 7, 1, padding=3)
        self.cond = nn.Conv1d(gin_channels, uic, 1)
        bloque = ResBlock1 if resblock == "1" else ResBlock2
        self.ups = nn.ModuleList()
        self.noise_convs = nn.ModuleList()
        self.resblocks = nn.ModuleList()
        for i, (u, k) in enumerate(zip(ur, uk, strict=True)):
            canales = uic // (2 ** (i + 1))
            self.ups.append(nn.ConvTranspose1d(
                uic // (2 ** i), canales, k, u, padding=(k - u) // 2))
            if i + 1 < len(ur):
                zancada = int(np.prod(ur[i + 1:]))
                self.noise_convs.append(nn.Conv1d(
                    1, canales, kernel_size=zancada * 2, stride=zancada, padding=zancada // 2))
            else:
                self.noise_convs.append(nn.Conv1d(1, canales, kernel_size=1))
            self.resblocks.extend(bloque(canales, kk, dd) for kk, dd in zip(rk, rd, strict=True))
        self.conv_post = nn.Conv1d(canales, 1, 7, 1, padding=3, bias=False)

    def forward(self, x, f0, g):
        fuente = self.m_source(f0)
        x = self.conv_pre(x) + self.cond(g)
        for i, (subida, ruido) in enumerate(zip(self.ups, self.noise_convs, strict=True)):
            x = subida(F.leaky_relu(x, PENDIENTE_LRELU)) + ruido(fuente)
            bloques = self.resblocks[i * self.num_kernels:(i + 1) * self.num_kernels]
            x = sum(b(x) for b in bloques) / self.num_kernels
        return torch.tanh(self.conv_post(F.leaky_relu(x)))


class SintetizadorEnVivo(nn.Module):
    """Mismos nombres de submodulos que SynthesizerTrnMs768NSFsid, para que
    el state_dict de cualquier modelo RVC v2 cargue tal cual."""

    def __init__(self, config):
        super().__init__()
        (_, _, inter, ocultos, filtros, n_heads, n_layers, kernel, _, resblock,
         rk, rd, ur, uic, uk, hablantes, gin, tasa) = config
        self.tasa = tasa
        self.inter = inter
        self.enc_p = TextEncoder768(inter, ocultos, filtros, n_heads, n_layers, kernel)
        self.dec = GeneratorNSF(inter, resblock, rk, rd, ur, uic, uk, gin, tasa)
        self.flow = ResidualCouplingBlock(inter, ocultos, 5, 1, 3, gin)
        self.emb_g = nn.Embedding(hablantes, gin)

    @staticmethod
    def _cola(x, n, eje):
        total = x.size(eje)
        return x.index_select(eje, torch.arange(total - n, total))

    def forward(self, phone, pitch, pitchf, sid, frames):
        n = frames[0]
        g = self.emb_g(sid).unsqueeze(-1)
        x = self.enc_p(phone, pitch)
        x = self._cola(x, torch.clamp(n + CONTEXTO_FLOW, max=x.size(2)), 2)
        media, log_escala = torch.split(self.enc_p.proj(x), self.inter, dim=1)
        z = media + torch.exp(log_escala) * torch.randn_like(media) * ESCALA_RUIDO
        z = self._cola(self.flow.inversa(z, g), n, 2)
        return self.dec(z, self._cola(pitchf, n, 1), g)
