"""Acha sozinho a porta serial do ESP32, sem precisar digitar COM3 (ou
/dev/ttyUSB0) toda vez. Funciona olhando o VID:PID do adaptador USB-serial,
que identifica o fabricante do chip (não o ESP32 em si, mas é raro ter mais
de um desses ligados ao mesmo tempo).

Chips conhecidos:
- CP210x (Silicon Labs) — comum em placas DevKitC clássicas.
- CH340 / CH9102 (WCH) — comum em placas mais baratas.
- USB-Serial/JTAG nativo do ESP32-S3/C3 (VID da própria Espressif).

Se nada bater, ainda dá para forçar a porta com --port na linha de comando
dos scripts que usam este módulo.
"""
from __future__ import annotations

import sys
from dataclasses import dataclass

try:
    from serial.tools import list_ports
except ImportError as exc:  # pragma: no cover
    sys.exit(
        "Faltou instalar as dependências. Rode:\n"
        "  pip install -r requirements.txt\n"
        f"(erro original: {exc})"
    )

# (vid, pid) -> descrição amigável
CHIPS_CONHECIDOS = {
    (0x10C4, 0xEA60): "Silicon Labs CP210x",
    (0x1A86, 0x7523): "WCH CH340",
    (0x1A86, 0x55D4): "WCH CH9102",
    (0x303A, 0x1001): "Espressif USB-Serial/JTAG nativo (ESP32-S3/C3)",
    (0x303A, 0x0002): "Espressif USB-Serial/JTAG nativo (variante)",
}


@dataclass
class Candidato:
    device: str
    descricao: str


def listar_candidatos() -> list[Candidato]:
    """Retorna as portas USB-serial que parecem ser um ESP32, pela VID:PID."""
    candidatos = []
    for porta in list_ports.comports():
        if porta.vid is None or porta.pid is None:
            continue
        chip = CHIPS_CONHECIDOS.get((porta.vid, porta.pid))
        if chip:
            candidatos.append(Candidato(porta.device, chip))
    return candidatos


def achar_porta(porta_forcada: str | None = None) -> str:
    """Decide qual porta usar.

    - Se `porta_forcada` foi passado (--port), usa ela sem perguntar nada.
    - Se exatamente um candidato bateu com os chips conhecidos, usa ele.
    - Se achou mais de um ou nenhum, avisa e pede para rodar de novo com
      --port <porta>.
    """
    if porta_forcada:
        return porta_forcada

    candidatos = listar_candidatos()

    if len(candidatos) == 1:
        c = candidatos[0]
        print(f"Porta encontrada automaticamente: {c.device} ({c.descricao})")
        return c.device

    if not candidatos:
        sys.exit(
            "Não achei nenhum ESP32 pelas portas USB conhecidas.\n"
            "Confira se ele está ligado e use --port <porta> "
            "(ex.: --port COM3 no Windows, --port /dev/ttyUSB0 no Linux)."
        )

    opcoes = "\n".join(f"  - {c.device} ({c.descricao})" for c in candidatos)
    sys.exit(
        f"Achei mais de uma porta candidata:\n{opcoes}\n"
        "Use --port <porta> para escolher qual é o ESP32 do EchoFi."
    )
