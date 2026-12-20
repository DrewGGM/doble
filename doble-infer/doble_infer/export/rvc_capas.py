# Arquitectura del sintetizador RVC v2, recortada a lo que hace falta para
# inferir y exportar a ONNX.
#
# Adaptado de Retrieval-based-Voice-Conversion-WebUI (etiqueta 20240604,
# infer/lib/infer_pack/{attentions_onnx,modules,commons}.py), que a su vez
# deriva de VITS (MIT, Jaehyeon Kim) y HiFi-GAN (MIT, Jungil Kong):
#
#   MIT License
#   Copyright (c) 2023 liujing04
#   Copyright (c) 2023 源文雨
#   Copyright (c) 2023 Ftps
#
#   Permission is hereby granted, free of charge, to any person obtaining a
#   copy of this software and associated documentation files (the
#   "Software"), to deal in the Software without restriction, including
#   without limitation the rights to use, copy, modify, merge, publish,
#   distribute, sublicense, and/or sell copies of the Software, and to permit
#   persons to whom the Software is furnished to do so, subject to the
#   following conditions: The above copyright notice and this permission
#   notice shall be included in all copies or substantial portions of the
#   Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND.
#
# Cambios respecto al original:
#   · Sin mascaras: en inferencia en vivo todas las tramas son validas, y una
#     mascara de unos no cambia ningun resultado.
#   · Sin weight_norm: los pesos se pliegan al cargar (ver rvc_sintetizador).
#   · La atencion relativa se calcula con un indice de banda (gather) en vez
#     de rellenar y trocear con longitudes de Python, que el trazado de ONNX
#     congela como constantes. Es la misma cuenta: fuera de la ventana de +-10
#     tramas la contribucion relativa es cero en ambos.
#   · Fuera discriminadores, codificador posterior y todo lo de entrenamiento.

import math

import torch
from torch import nn
from torch.nn import functional as F

PENDIENTE_LRELU = 0.1


def relleno(kernel, dilatacion=1):
    return (kernel * dilatacion - dilatacion) // 2


class LayerNorm(nn.Module):
    """LayerNorm sobre el eje de canales de un tensor [b, c, t]."""

    def __init__(self, canales, eps=1e-5):
        super().__init__()
        self.canales = canales
        self.eps = eps
        self.gamma = nn.Parameter(torch.ones(canales))
        self.beta = nn.Parameter(torch.zeros(canales))

    def forward(self, x):
        x = F.layer_norm(x.transpose(1, -1), (self.canales,), self.gamma, self.beta, self.eps)
        return x.transpose(1, -1)


class MultiHeadAttention(nn.Module):
    """Autoatencion con posiciones relativas en una ventana de +-window."""

    def __init__(self, canales, n_heads, window_size=10):
        super().__init__()
        self.n_heads = n_heads
        self.k_channels = canales // n_heads
        self.window_size = window_size
        self.conv_q = nn.Conv1d(canales, canales, 1)
        self.conv_k = nn.Conv1d(canales, canales, 1)
        self.conv_v = nn.Conv1d(canales, canales, 1)
        self.conv_o = nn.Conv1d(canales, canales, 1)
        relativas = 2 * window_size + 1
        self.emb_rel_k = nn.Parameter(torch.zeros(1, relativas, self.k_channels))
        self.emb_rel_v = nn.Parameter(torch.zeros(1, relativas, self.k_channels))

    def _banda(self, longitud):
        """Para cada par (i, j): que columna relativa le toca y si cae dentro
        de la ventana."""
        pos = torch.arange(longitud)
        desfase = pos.unsqueeze(0) - pos.unsqueeze(1)          # j - i
        dentro = desfase.abs() <= self.window_size
        indice = (desfase + self.window_size).clamp(0, 2 * self.window_size)
        return indice, dentro

    def _columnas(self, longitud):
        """Para cada (i, desfase r): la columna j = i + r y si existe."""
        pos = torch.arange(longitud)
        relativos = torch.arange(2 * self.window_size + 1) - self.window_size
        columna = pos.unsqueeze(1) + relativos.unsqueeze(0)
        existe = (columna >= 0) & (columna < longitud)
        return columna.clamp(0, longitud - 1), existe

    def forward(self, x):
        b, d, t = x.shape
        def cabezas(y):
            return y.view(b, self.n_heads, self.k_channels, t).transpose(2, 3)
        q = cabezas(self.conv_q(x)) / math.sqrt(self.k_channels)
        k = cabezas(self.conv_k(x))
        v = cabezas(self.conv_v(x))

        indice, dentro = self._banda(t)
        rel_k = torch.matmul(q, self.emb_rel_k.unsqueeze(0).transpose(-2, -1))
        locales = torch.gather(rel_k, -1, indice.expand(b, self.n_heads, t, t))
        locales = locales * dentro.to(q.dtype)
        p = F.softmax(torch.matmul(q, k.transpose(-2, -1)) + locales, dim=-1)

        # Peso de atencion de cada desfase relativo r: p[i, i + r].
        columna, existe = self._columnas(t)
        anchura = 2 * self.window_size + 1
        pesos_rel = torch.gather(p, -1, columna.expand(b, self.n_heads, t, anchura))
        pesos_rel = pesos_rel * existe.to(p.dtype)
        salida = torch.matmul(p, v) + torch.matmul(pesos_rel, self.emb_rel_v.unsqueeze(0))
        return self.conv_o(salida.transpose(2, 3).contiguous().view(b, d, t))


class FFN(nn.Module):
    def __init__(self, canales, filtros, kernel):
        super().__init__()
        self.kernel = kernel
        self.conv_1 = nn.Conv1d(canales, filtros, kernel)
        self.conv_2 = nn.Conv1d(filtros, canales, kernel)

    def _mismo(self, x):
        return F.pad(x, [(self.kernel - 1) // 2, self.kernel // 2])

    def forward(self, x):
        return self.conv_2(self._mismo(torch.relu(self.conv_1(self._mismo(x)))))


class Encoder(nn.Module):
    """Pila de transformer post-LN del codificador de texto de VITS."""

    def __init__(self, ocultos, filtros, n_heads, n_layers, kernel):
        super().__init__()
        self.attn_layers = nn.ModuleList(
            MultiHeadAttention(ocultos, n_heads) for _ in range(n_layers))
        self.norm_layers_1 = nn.ModuleList(LayerNorm(ocultos) for _ in range(n_layers))
        self.ffn_layers = nn.ModuleList(
            FFN(ocultos, filtros, kernel) for _ in range(n_layers))
        self.norm_layers_2 = nn.ModuleList(LayerNorm(ocultos) for _ in range(n_layers))

    def forward(self, x):
        capas = zip(self.attn_layers, self.norm_layers_1, self.ffn_layers, self.norm_layers_2,
                    strict=True)
        for atencion, norma_1, ffn, norma_2 in capas:
            x = norma_1(x + atencion(x))
            x = norma_2(x + ffn(x))
        return x


class WN(nn.Module):
    """Red WaveNet no causal con condicionamiento global por hablante."""

    def __init__(self, ocultos, kernel, dilatacion, n_layers, gin_channels):
        super().__init__()
        self.ocultos = ocultos
        self.n_layers = n_layers
        self.cond_layer = nn.Conv1d(gin_channels, 2 * ocultos * n_layers, 1)
        self.in_layers = nn.ModuleList()
        self.res_skip_layers = nn.ModuleList()
        for i in range(n_layers):
            d = dilatacion ** i
            self.in_layers.append(
                nn.Conv1d(ocultos, 2 * ocultos, kernel, dilation=d, padding=relleno(kernel, d)))
            salida = 2 * ocultos if i < n_layers - 1 else ocultos
            self.res_skip_layers.append(nn.Conv1d(ocultos, salida, 1))

    def forward(self, x, g):
        salida = torch.zeros_like(x)
        g = self.cond_layer(g)
        h = self.ocultos
        pares = zip(self.in_layers, self.res_skip_layers, strict=True)
        for i, (capa_in, capa_res) in enumerate(pares):
            z = capa_in(x) + g[:, i * 2 * h:(i + 1) * 2 * h, :]
            activ = torch.tanh(z[:, :h]) * torch.sigmoid(z[:, h:])
            res_skip = capa_res(activ)
            if i < self.n_layers - 1:
                x = x + res_skip[:, :h]
                salida = salida + res_skip[:, h:]
            else:
                salida = salida + res_skip
        return salida


class ResidualCouplingLayer(nn.Module):
    """Acoplamiento afin de solo media: invertible por construccion."""

    def __init__(self, canales, ocultos, kernel, dilatacion, n_layers, gin_channels):
        super().__init__()
        self.mitad = canales // 2
        self.pre = nn.Conv1d(self.mitad, ocultos, 1)
        self.enc = WN(ocultos, kernel, dilatacion, n_layers, gin_channels)
        self.post = nn.Conv1d(ocultos, self.mitad, 1)

    def inversa(self, x, g):
        x0, x1 = torch.split(x, [self.mitad, self.mitad], 1)
        media = self.post(self.enc(self.pre(x0), g))
        return torch.cat([x0, x1 - media], 1)


class Flip(nn.Module):
    """Sin parametros: solo ocupa su indice en la lista, como en el original."""


class ResidualCouplingBlock(nn.Module):
    def __init__(self, canales, ocultos, kernel, dilatacion, n_layers, gin_channels, n_flows=4):
        super().__init__()
        self.flows = nn.ModuleList()
        for _ in range(n_flows):
            self.flows.append(ResidualCouplingLayer(
                canales, ocultos, kernel, dilatacion, n_layers, gin_channels))
            self.flows.append(Flip())

    def inversa(self, x, g):
        for flujo in reversed(self.flows):
            x = torch.flip(x, [1]) if isinstance(flujo, Flip) else flujo.inversa(x, g)
        return x


class ResBlock1(nn.Module):
    def __init__(self, canales, kernel, dilataciones):
        super().__init__()
        self.convs1 = nn.ModuleList(
            nn.Conv1d(canales, canales, kernel, dilation=d, padding=relleno(kernel, d))
            for d in dilataciones)
        self.convs2 = nn.ModuleList(
            nn.Conv1d(canales, canales, kernel, padding=relleno(kernel))
            for _ in dilataciones)

    def forward(self, x):
        for c1, c2 in zip(self.convs1, self.convs2, strict=True):
            xt = c2(F.leaky_relu(c1(F.leaky_relu(x, PENDIENTE_LRELU)), PENDIENTE_LRELU))
            x = x + xt
        return x


class ResBlock2(nn.Module):
    def __init__(self, canales, kernel, dilataciones):
        super().__init__()
        self.convs = nn.ModuleList(
            nn.Conv1d(canales, canales, kernel, dilation=d, padding=relleno(kernel, d))
            for d in dilataciones)

    def forward(self, x):
        for c in self.convs:
            x = x + c(F.leaky_relu(x, PENDIENTE_LRELU))
        return x
