#!/usr/bin/env python3
"""
用官方 PyTorch 模型验证一张 80×80 人脸裁剪图的活体分类。

预处理与官方 anti_spoof_predict.py 保持一致：
  - 输入 BGR（--rgb 可切换成 RGB 对照）
  - **0-255 原始像素**（官方 functional.to_tensor 里 div(255) 被注释掉了）
  - 不做 ImageNet 均值方差归一化

官方 test.py 的类别约定：下标 1 = 真人（Real Face）。

用法（Windows）：

    python tools\\check_liveness_crop.py debug\\liveness_164943_581_0.jpg ^
        --weights Silent-Face-Anti-Spoofing\\resources\\anti_spoof_models\\2.7_80x80_MiniFASNetV2.pth ^
        --repo Silent-Face-Anti-Spoofing
"""

import argparse
import os
import sys


def load_state_dict(weights_path):
    import torch

    try:
        state = torch.load(weights_path, map_location="cpu", weights_only=True)
    except TypeError:
        state = torch.load(weights_path, map_location="cpu")
    except Exception:
        state = torch.load(weights_path, map_location="cpu", weights_only=False)

    if isinstance(state, dict) and "state_dict" in state:
        state = state["state_dict"]
    if state and all(key.startswith("module.") for key in state):
        state = {key[len("module."):]: value for key, value in state.items()}
    return state


def main() -> int:
    parser = argparse.ArgumentParser(description="Classify a liveness crop with the official PyTorch model")
    parser.add_argument("image", help="80x80 crop image")
    parser.add_argument("--weights", required=True, help="2.7_80x80_MiniFASNetV2.pth")
    parser.add_argument("--repo", default="Silent-Face-Anti-Spoofing", help="repo root")
    parser.add_argument("--rgb", action="store_true", help="use RGB instead of the official BGR")
    parser.add_argument("--onnx", default="", help="optional: compare against this ONNX model")
    args = parser.parse_args()

    import numpy as np
    import torch
    from PIL import Image

    sys.path.insert(0, os.path.abspath(args.repo))
    from src.model_lib.MiniFASNet import MiniFASNetV2  # noqa: E402

    image = Image.open(args.image).convert("RGB").resize((80, 80))
    array = np.asarray(image).astype(np.float32)  # 官方模型期望 0-255，不除以 255
    if not args.rgb:
        array = array[:, :, ::-1].copy()  # 官方输入为 BGR

    tensor = torch.from_numpy(array.transpose(2, 0, 1)).unsqueeze(0).float()

    model = MiniFASNetV2(conv6_kernel=(5, 5))
    model.load_state_dict(load_state_dict(args.weights))
    model.eval()

    with torch.no_grad():
        logits = model(tensor)
        probs = torch.softmax(logits, dim=1)[0].tolist()

    print(f"image: {args.image}  mode: {'RGB' if args.rgb else 'BGR'}")
    print("pytorch probs: [0] %.6f  [1] %.6f  [2] %.6f"
          % (probs[0], probs[1], probs[2]))
    print("pytorch real score (class 1): %.6f" % probs[1])

    if args.onnx:
        import numpy as np
        import onnxruntime as ort

        session = ort.InferenceSession(args.onnx, providers=["CPUExecutionProvider"])
        input_name = session.get_inputs()[0].name
        onnx_output = session.run(None, {input_name: tensor.numpy()})[0][0]

        shifted = onnx_output - onnx_output.max()
        exp_values = np.exp(shifted)
        onnx_probs = exp_values / exp_values.sum()

        print("onnx    probs: [0] %.6f  [1] %.6f  [2] %.6f"
              % (onnx_probs[0], onnx_probs[1], onnx_probs[2]))
        print("onnx    real score (class 1): %.6f" % onnx_probs[1])

        torch_logits = logits[0].cpu().numpy()
        print("max |torch - onnx| logits: %.6f"
              % float(np.abs(torch_logits - onnx_output).max()))

    return 0


if __name__ == "__main__":
    raise SystemExit(main())