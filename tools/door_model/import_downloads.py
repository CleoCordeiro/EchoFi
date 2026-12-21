"""Organiza as fotos baixadas pelo painel para o treino.

O painel baixa arquivos open_<AAAAMMDD-HH>_<MMSS>.pgm e
closed_<AAAAMMDD-HH>_<MMSS>.pgm (normalmente na pasta Downloads). Este
script move para data/door/{open,closed}/ (nome <sessão>_<MMSS>.pgm) e
grava data/door/roi.json com a região da porta que a placa usa agora.

    python import_downloads.py --src ~/Downloads --ip 192.168.1.172
    python import_downloads.py --src ~/Downloads --roi 10,0,80,100
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parent.parent / "data" / "door"
NAME = re.compile(r"^(open|closed)_(\d{8}-\d{2}|boot-\d{2})_(\d+)(?: \(\d+\))?\.pgm$")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", type=Path, required=True, help="pasta com os .pgm baixados")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--ip", help="IP da placa, para ler a ROI atual (/status)")
    ap.add_argument("--roi", help="ROI manual x,y,w,h (% da imagem)")
    ap.add_argument("--keep", action="store_true", help="copia em vez de mover")
    args = ap.parse_args()

    if args.roi:
        x, y, w, h = (int(v) for v in args.roi.split(","))
        roi = {"x": x, "y": y, "w": w, "h": h}
    elif args.ip:
        with urllib.request.urlopen(f"http://{args.ip}/status", timeout=20) as r:
            roi = json.loads(r.read())["roi"]
    else:
        raise SystemExit("Informe --ip da placa ou --roi x,y,w,h (a ROI usada ao tirar as fotos).")

    roi_file = args.out / "roi.json"
    if roi_file.exists() and json.loads(roi_file.read_text()) != roi:
        raise SystemExit(f"A ROI {roi} difere da das fotos já importadas ({roi_file.read_text().strip()}).")

    n = {"open": 0, "closed": 0}
    for p in sorted(args.src.glob("*.pgm")):
        m = NAME.match(p.name)
        if not m:
            continue
        label, session, rest = m.groups()
        dest_dir = args.out / label
        dest_dir.mkdir(parents=True, exist_ok=True)
        dest = dest_dir / f"{session}_{rest}.pgm"
        (shutil.copy2 if args.keep else shutil.move)(p, dest)
        n[label] += 1
    args.out.mkdir(parents=True, exist_ok=True)
    roi_file.write_text(json.dumps(roi))
    print(f"Importadas: {n['open']} abertas, {n['closed']} fechadas em {args.out}. ROI {roi}")


if __name__ == "__main__":
    main()
