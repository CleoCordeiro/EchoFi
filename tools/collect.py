#!/usr/bin/env python3
"""Grava amostras de CSI do ESP32 (EchoFi) com um rótulo, para treinar o
detector de movimento/presença (Fase 1) e, mais adiante, o classificador da
porta (Fase 2).

Uso típico:
    python collect.py --label vazio --seconds 120
    python collect.py --label andando --seconds 60
    python collect.py --label aberta --seconds 120
    python collect.py --port COM3 --label fechada --seconds 120   # força a porta

Cada execução cria um arquivo novo em data/<label>_<timestamp>.csv. O
firmware (firmware/main) manda uma linha por amostra assim:

    CSI,<timestamp_us>,<rssi>,<canal>,<sig_mode>,<mac>,<n>,<v0>,<v1>,...,<vn-1>

Este script só grava o que chega — a limpeza, a conversão para amplitude por
subportadora e a extração de características ficam num passo seguinte
(mantém a gravação simples e rápida, sem perder amostras por processamento).
"""
from __future__ import annotations

import argparse
import csv
import sys
import time
from pathlib import Path

import serial

sys.path.insert(0, str(Path(__file__).parent))
from echofi.serial_port import achar_porta  # noqa: E402

BAUD_PADRAO = 921600
PASTA_DADOS = Path(__file__).parent.parent / "data"


def parse_args() -> argparse.Namespace:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--label", required=True, help="rótulo da gravação (ex.: aberta, fechada, vazio, andando)")
    p.add_argument("--seconds", type=float, required=True, help="duração da gravação, em segundos")
    p.add_argument("--port", default=None, help="força a porta serial (senão, tenta achar sozinho)")
    p.add_argument("--baud", type=int, default=BAUD_PADRAO)
    p.add_argument("--out", default=None, help="caminho do CSV de saída (senão, gera em data/)")
    return p.parse_args()


def caminho_saida(label: str, out: str | None) -> Path:
    if out:
        return Path(out)
    PASTA_DADOS.mkdir(exist_ok=True)
    ts = time.strftime("%Y%m%d_%H%M%S")
    return PASTA_DADOS / f"{label}_{ts}.csv"


def ler_linhas(ser: serial.Serial, fim: float):
    """Gera as linhas que chegam pela serial até o instante `fim` (monotonic).

    Lê só o que já está em in_waiting em vez de readline(): no Windows, com o
    driver FTDI, readline() com timeout chegou a ficar bloqueado para sempre.
    """
    pendente = b""
    while time.monotonic() < fim:
        n = ser.in_waiting
        if not n:
            time.sleep(0.01)
            continue
        pendente += ser.read(n)
        *linhas, pendente = pendente.split(b"\n")
        for bruta in linhas:
            yield bruta.decode("ascii", errors="replace").strip()


def main() -> None:
    args = parse_args()
    porta = achar_porta(args.port)
    destino = caminho_saida(args.label, args.out)

    print(f"Gravando '{args.label}' por {args.seconds:.0f} s em {porta} -> {destino}")
    print("Ctrl+C para parar antes do tempo.")

    n_amostras = 0
    fim = time.monotonic() + args.seconds

    # DTR/RTS desligados antes de abrir: em placas com auto-reset, RTS ligado
    # segura o EN do ESP32 em nível baixo (chip parado em reset, sem dados).
    ser = serial.Serial()
    ser.port = porta
    ser.baudrate = args.baud
    ser.timeout = 0  # leitura não bloqueante; ver ler_linhas()
    ser.dtr = False
    ser.rts = False
    ser.open()

    with ser, destino.open("w", newline="") as f:
        escritor = csv.writer(f)
        escritor.writerow(["label", "gravado_em_utc", "timestamp_us", "rssi", "canal", "sig_mode", "mac", "n_valores", "valores"])

        # Descarta o que já estava no buffer (lixo de antes de começar a gravar).
        ser.reset_input_buffer()

        try:
            for linha in ler_linhas(ser, fim):
                if not linha.startswith("CSI,"):
                    continue  # log normal do firmware, não é uma amostra

                campos = linha.split(",")
                # CSI,timestamp_us,rssi,canal,sig_mode,mac,n,v0,v1,...
                if len(campos) < 8:
                    continue  # linha cortada, melhor descartar do que gravar errado
                _, ts_us, rssi, canal, sig_mode, mac, n, *valores = campos
                if len(valores) != int(n):
                    continue

                escritor.writerow([
                    args.label,
                    time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
                    ts_us, rssi, canal, sig_mode, mac, n,
                    " ".join(valores),
                ])
                n_amostras += 1
                if n_amostras % 100 == 0:
                    print(f"  {n_amostras} amostras...")
        except KeyboardInterrupt:
            print("\nParado pelo usuário.")

    print(f"Pronto: {n_amostras} amostras gravadas em {destino}")


if __name__ == "__main__":
    main()
