# Ferramentas EchoFi (PC)

Scripts em Python para gravar e rotular amostras de CSI vindas do firmware
(veja `../firmware/README.md`).

## Instalar

```bash
cd tools
python -m venv .venv
. .venv/bin/activate        # Windows: .venv\Scripts\activate
pip install -r requirements.txt
```

## Gravar uma sessão rotulada

```bash
python collect.py --label vazio --seconds 120
python collect.py --label andando --seconds 60
python collect.py --label aberta --seconds 120
python collect.py --label fechada --seconds 120
```

O script acha a porta serial sozinho pelo chip USB do ESP32 (CP210x,
CH340/CH9102 ou o USB nativo do S3). Se achar mais de uma porta candidata,
ou nenhuma, ele avisa e você força com `--port`:

```bash
python collect.py --label aberta --seconds 120 --port COM3       # Windows
python collect.py --label aberta --seconds 120 --port /dev/ttyUSB0  # Linux
```

Cada gravação vira um arquivo novo em `../data/<label>_<data-hora>.csv`.

## Dicas para gravar bem

- Grave várias sessões curtas de cada estado, em horários diferentes, com e
  sem pessoas no quarto. Uma sessão só de cada lado faz o modelo aprender o
  horário, não o que você quer detectar.
- Para "vazio" e "andando": feche a porta primeiro, grave um tempo parado
  no quarto vazio, depois grave andando por ele.
- Para "aberta"/"fechada" (Fase 2): grave com o quarto em uso normal, não só
  parado — é assim que vai ser usado de verdade.
