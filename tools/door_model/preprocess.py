"""Pré-processamento idêntico ao firmware (firmware/main/door_image.c).

Recorta a ROI (porcentagem da imagem) e reduz para 96x96 por média de
blocos, com a mesma conta de inteiros do C. Se mudar aqui, mude lá (e
retreine).
"""
from __future__ import annotations

import numpy as np

NN_W = 96
NN_H = 96


def _clamp(v: int, lo: int, hi: int) -> int:
    return max(lo, min(hi, v))


def preprocess(gray: np.ndarray, roi: dict) -> np.ndarray:
    """gray: uint8 (altura, largura). Devolve uint8 (96, 96)."""
    height, width = gray.shape
    rx = _clamp(roi["x"], 0, 99) * width // 100
    ry = _clamp(roi["y"], 0, 99) * height // 100
    rw = _clamp(roi["w"], 1, 100) * width // 100
    rh = _clamp(roi["h"], 1, 100) * height // 100
    rw = min(rw, width - rx)
    rh = min(rh, height - ry)
    if rw < NN_W // 2 or rh < NN_H // 2:
        raise ValueError("ROI pequena demais")

    # imagem integral para somar blocos de uma vez
    integral = np.zeros((height + 1, width + 1), dtype=np.int64)
    integral[1:, 1:] = gray.astype(np.int64).cumsum(0).cumsum(1)

    out = np.zeros((NN_H, NN_W), dtype=np.uint8)
    for oy in range(NN_H):
        y0 = ry + oy * rh // NN_H
        y1 = max(ry + (oy + 1) * rh // NN_H, y0 + 1)
        for ox in range(NN_W):
            x0 = rx + ox * rw // NN_W
            x1 = max(rx + (ox + 1) * rw // NN_W, x0 + 1)
            s = (integral[y1, x1] - integral[y0, x1] - integral[y1, x0] + integral[y0, x0])
            n = (x1 - x0) * (y1 - y0)
            out[oy, ox] = (s + n // 2) // n
    return out


def read_pgm(path) -> np.ndarray:
    with open(path, "rb") as f:
        data = f.read()
    # cabeçalho P5\n<w> <h>\n255\n
    parts = data.split(b"\n", 3)
    if parts[0] != b"P5":
        raise ValueError(f"{path}: não é PGM P5")
    w, h = (int(v) for v in parts[1].split())
    pixels = np.frombuffer(parts[3], dtype=np.uint8)
    if pixels.size < w * h:
        raise ValueError(f"{path}: arquivo truncado")
    return pixels[: w * h].reshape(h, w)
