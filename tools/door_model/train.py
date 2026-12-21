"""Treina a rede da porta e exporta o modelo int8 para o firmware.

    python train.py                       # usa ../../data/door
    python train.py --epochs 40

Gera ../../firmware/model/door.tflite (o firmware embute o arquivo no
próximo build). Classes: closed=0, open=1.
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

import numpy as np

from preprocess import NN_H, NN_W, preprocess, read_pgm

HERE = Path(__file__).resolve().parent
DEFAULT_DATA = HERE.parent.parent / "data" / "door"
DEFAULT_OUT = HERE.parent.parent / "firmware" / "model" / "door.tflite"
CLASSES = ["closed", "open"]


def load_dataset(data_dir: Path):
    roi = json.loads((data_dir / "roi.json").read_text())
    images, labels, sessions = [], [], []
    for label, cls in enumerate(CLASSES):
        for p in sorted((data_dir / cls).glob("*.pgm")):
            images.append(preprocess(read_pgm(p), roi))
            labels.append(label)
            sessions.append(re.sub(r"_\d+$", "", p.stem))
    if not images:
        raise SystemExit(f"Sem fotos em {data_dir}. Use capture_door.py primeiro.")
    return np.stack(images), np.array(labels), np.array(sessions)


def split_by_session(labels, sessions, rng):
    """Separa ~20% das sessões de cada classe para validação (fotos da mesma
    sessão são quase iguais; misturá-las infla a acurácia)."""
    val = np.zeros(len(labels), dtype=bool)
    ok = True
    for label in range(len(CLASSES)):
        uniq = np.unique(sessions[labels == label])
        if len(uniq) < 2:
            ok = False
            continue
        n_val = max(1, int(round(len(uniq) * 0.2)))
        pick = rng.choice(uniq, size=n_val, replace=False)
        val |= (labels == label) & np.isin(sessions, pick)
    if not ok:
        print("AVISO: alguma classe tem uma sessão só. Validando com fotos aleatórias: "
              "a acurácia sai otimista. Grave sessões em horários/luzes diferentes.")
        val = rng.random(len(labels)) < 0.2
    return ~val, val


def build_model(batch_size=None):
    import tensorflow as tf
    L = tf.keras.layers
    return tf.keras.Sequential([
        L.Input((NN_H, NN_W, 1), batch_size=batch_size),
        L.Conv2D(8, 3, strides=2, padding="same", activation="relu"),    # 48x48
        L.Conv2D(16, 3, strides=2, padding="same", activation="relu"),   # 24x24
        L.Conv2D(32, 3, strides=2, padding="same", activation="relu"),   # 12x12
        L.Conv2D(32, 3, strides=2, padding="same", activation="relu"),   # 6x6
        L.Reshape((6 * 6 * 32,)),
        L.Dropout(0.3),
        L.Dense(32, activation="relu"),
        L.Dense(2, activation="softmax"),
    ])


def augment(tf, x):
    """x: (B, 96, 96, 1) em 0..1. Luz, contraste, ruído e pequeno deslocamento
    (a câmera pode mover um pouco). Sem espelhar: o lado da porta importa."""
    b = tf.shape(x)[0]
    gain = tf.random.uniform([b, 1, 1, 1], 0.4, 1.6)
    bias = tf.random.uniform([b, 1, 1, 1], -0.15, 0.15)
    x = x * gain + bias
    x = x + tf.random.normal(tf.shape(x), stddev=0.02)
    shift = tf.random.uniform([2], -4, 5, dtype=tf.int32)
    x = tf.roll(x, shift=shift, axis=[1, 2])
    return tf.clip_by_value(x, 0.0, 1.0)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, default=DEFAULT_DATA)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()

    import tensorflow as tf
    tf.keras.utils.set_random_seed(args.seed)
    rng = np.random.default_rng(args.seed)

    imgs, labels, sessions = load_dataset(args.data)
    x = (imgs.astype(np.float32) / 255.0)[..., None]
    print({c: int((labels == i).sum()) for i, c in enumerate(CLASSES)}, "fotos;",
          len(np.unique(sessions)), "sessões")
    tr, va = split_by_session(labels, sessions, rng)
    print(f"treino {tr.sum()} fotos, validação {va.sum()} fotos")

    model = build_model()
    model.compile(optimizer=tf.keras.optimizers.Adam(1e-3),
                  loss="sparse_categorical_crossentropy", metrics=["accuracy"])

    ds = (tf.data.Dataset.from_tensor_slices((x[tr], labels[tr]))
          .shuffle(len(labels), seed=args.seed).batch(32)
          .map(lambda a, l: (augment(tf, a), l)).prefetch(2))
    val_data = (x[va], labels[va]) if va.any() else None
    model.fit(ds, epochs=args.epochs, validation_data=val_data, verbose=2)

    # --- quantização int8 completa (entrada e saída int8) ---
    def representative():
        for i in rng.choice(np.where(tr)[0], size=min(200, int(tr.sum())), replace=True):
            yield [x[i:i + 1]]

    # Cópia com lote fixo em 1: com lote dinâmico o Keras gera operações
    # SHAPE/PACK/STRIDED_SLICE que o firmware (TFLM) não inclui.
    export = build_model(batch_size=1)
    export.set_weights(model.get_weights())
    conv = tf.lite.TFLiteConverter.from_keras_model(export)
    conv.optimizations = [tf.lite.Optimize.DEFAULT]
    conv.representative_dataset = representative
    conv.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    conv.inference_input_type = tf.int8
    conv.inference_output_type = tf.int8
    tflite = conv.convert()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(tflite)
    print(f"modelo salvo em {args.out} ({len(tflite)} bytes)")

    # --- confere o modelo int8 de verdade (é o que roda na placa) ---
    interp = tf.lite.Interpreter(
        model_content=tflite,
        experimental_op_resolver_type=tf.lite.experimental.OpResolverType.BUILTIN_WITHOUT_DEFAULT_DELEGATES)
    interp.allocate_tensors()
    inp, out = interp.get_input_details()[0], interp.get_output_details()[0]
    s_in, z_in = inp["quantization"]
    s_out, z_out = out["quantization"]
    ops = sorted({d["op_name"] for d in interp._get_ops_details()})
    print("operações do modelo:", ops)
    allowed = {"CONV_2D", "RESHAPE", "FULLY_CONNECTED", "SOFTMAX", "MAX_POOL_2D", "QUANTIZE"}
    if not set(ops) <= allowed:
        raise SystemExit(f"Operações fora das registradas em door_nn.cc: {set(ops) - allowed}")

    idx = np.where(va)[0] if va.any() else np.where(tr)[0]
    conf = np.zeros((2, 2), dtype=int)
    for i in idx:
        q = np.clip(np.round(x[i:i + 1] / s_in) + z_in, -128, 127).astype(np.int8)
        interp.set_tensor(inp["index"], q)
        interp.invoke()
        p = (interp.get_tensor(out["index"])[0].astype(np.float32) - z_out) * s_out
        conf[labels[i], int(p[1] > p[0])] += 1
    acc = np.trace(conf) / conf.sum()
    print(f"int8 {'validação' if va.any() else 'TREINO (sem validação)'}: acurácia {acc:.3f}")
    print("matriz (linha=real, coluna=previsto) [closed, open]:\n", conf)
    print("Falso 'aberta' (real closed, previsto open) é o erro que desliga o ar à toa:",
          conf[0, 1], "de", conf[0].sum())


if __name__ == "__main__":
    main()
