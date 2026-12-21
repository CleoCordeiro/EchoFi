# Ferramentas EchoFi (PC)

## Modelo da porta (IA)

A rede neural que decide "porta aberta/fechada" é treinada no PC com fotos
da própria câmera e exportada para o firmware. Passo a passo:

```bash
cd tools
python -m venv .venv
. .venv/bin/activate        # Windows: .venv\Scripts\activate
pip install -r door_model/requirements.txt
```

1. **Ligue a placa** (ou aperte EN): por 10 min ela sobe o modo de
   configuração. O IP aparece no log serial (`Configuração em http://...`).
2. Abra `http://<ip>/`, enquadre a porta e salve a região da porta (ROI).
3. **Tire as fotos** (várias sessões, horários e luzes diferentes):

```bash
python door_model/capture_door.py --ip 192.168.1.50 --label closed --count 40
python door_model/capture_door.py --ip 192.168.1.50 --label open   --count 40
```

   As fotos vão para `../data/door/{closed,open}/` (fora do git).
4. **Treine** (gera `../firmware/model/door.tflite` e mostra acurácia e
   matriz de confusão do modelo int8 em sessões separadas):

```bash
python door_model/train.py
```

5. Recompile e grave o firmware: o modelo é embutido automaticamente.

O pré-processamento do treino (`door_model/preprocess.py`) é idêntico ao do
firmware (`firmware/main/door_image.c`). Mexeu num, mexa no outro e retreine.

## Achar a porta serial

`echofi/serial_port.py` acha sozinho a porta do ESP32 pelo chip USB
(CP210x, CH340/CH9102 ou USB nativo), sem precisar digitar COM3/COM4.
