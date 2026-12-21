"""Tira fotos da porta pela câmera da placa e guarda rotuladas para o treino.

A placa precisa estar no modo de configuração (logo depois de ligar/reiniciar,
por 10 min por padrão); o IP aparece no log serial ("Configuração em
http://...") e no seu roteador.

    python capture_door.py --ip 192.168.1.50 --label closed --count 40 --interval 3
    python capture_door.py --ip 192.168.1.50 --label open   --count 40 --interval 3

Dicas de dataset (o que mais pesa na qualidade):
- Faça várias sessões (--session) em horas e luzes diferentes: manhã, tarde,
  fim do dia, luz acesa, cortina aberta/fechada, com pessoas e objetos
  mudando de lugar. Sessões diferentes são usadas para validar o modelo.
- "open" é qualquer abertura que você quer que conte como aberta. Varie o
  ângulo (meio aberta, toda aberta). Não misture "meio aberta" no "closed".
- Não precisa de foto no escuro: sem LED IR o firmware nem consulta a rede
  quando o quarto está escuro.
"""
from __future__ import annotations

import argparse
import json
import time
import urllib.request
from datetime import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parent.parent / "data" / "door"


def get(url: str, timeout: float = 20) -> bytes:
    with urllib.request.urlopen(url, timeout=timeout) as r:
        return r.read()


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ip", required=True, help="IP da placa (modo de configuração)")
    ap.add_argument("--label", required=True, choices=["closed", "open"])
    ap.add_argument("--count", type=int, default=30)
    ap.add_argument("--interval", type=float, default=3.0, help="segundos entre fotos")
    ap.add_argument("--session", default=datetime.now().strftime("%Y%m%d-%H%M%S"),
                    help="nome da sessão (fotos da mesma sessão ficam juntas na validação)")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()

    base = f"http://{args.ip}"
    status = json.loads(get(f"{base}/status"))
    roi = status["roi"]
    out_dir = args.out / args.label
    out_dir.mkdir(parents=True, exist_ok=True)

    roi_file = args.out / "roi.json"
    if roi_file.exists() and json.loads(roi_file.read_text()) != roi:
        raise SystemExit(
            f"A ROI da placa {roi} é diferente da usada nas fotos anteriores "
            f"({roi_file.read_text().strip()}). Fotos antigas e novas precisam da "
            "mesma ROI: apague data/door ou volte a ROI na placa.")
    roi_file.write_text(json.dumps(roi))

    print(f"ROI da placa: {roi}. Gravando {args.count} fotos '{args.label}' em {out_dir}")
    for i in range(args.count):
        pgm = get(f"{base}/snap.pgm")
        (out_dir / f"{args.session}_{i:03d}.pgm").write_bytes(pgm)
        print(f"  {i + 1}/{args.count}")
        time.sleep(args.interval)


if __name__ == "__main__":
    main()
