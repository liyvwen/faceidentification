#!/usr/bin/env python3
"""
把 Silent-Face-Anti-Spoofing 的 MiniFASNetV2 权重导出为 ONNX。

准备（在 Linux 开发机上执行，Pi 上不需要 Python）：

    python3 -m pip install --upgrade torch onnx \
        --index-url https://download.pytorch.org/whl/cpu
    git clone https://github.com/minivision-ai/Silent-Face-Anti-Spoofing.git
    cd Silent-Face-Anti-Spoofing
    # 权重位于 resources/anti_spoof_models/2.7_80x80_MiniFASNetV2.pth
    cd ..

    python3 tools/export_minifasnet_onnx.py \
        Silent-Face-Anti-Spoofing/resources/anti_spoof_models/2.7_80x80_MiniFASNetV2.pth \
        models/minifasnet_v2.onnx \
        --repo Silent-Face-Anti-Spoofing

导出后用 netron 或下面这段代码确认输入输出形状：

    python3 -c "import onnx; m=onnx.load('models/minifasnet_v2.onnx'); \
        print([ (i.name, i.type.tensor_type.shape) for i in m.graph.input ])"

期望：输入 1x3x80x80，输出 1x3（三分类 logits）。
"""

import argparse
import os
import sys


def main() -> int:
    parser = argparse.ArgumentParser(description="Export MiniFASNetV2 to ONNX")
    parser.add_argument("weights", help="2.7_80x80_MiniFASNetV2.pth 路径")
    parser.add_argument("output", help="输出 onnx 路径")
    parser.add_argument("--repo", default="Silent-Face-Anti-Spoofing",
                        help="Silent-Face-Anti-Spoofing 仓库根目录")
    parser.add_argument("--opset", type=int, default=11, help="ONNX opset 版本")
    args = parser.parse_args()

    import torch  # 延迟导入，缺少依赖时给出清晰报错

    sys.path.insert(0, os.path.abspath(args.repo))
    from src.model_lib.MiniFASNet import MiniFASNetV2  # noqa: E402

    model = MiniFASNetV2(conv6_kernel=(5, 5))

    # 兼容不同 torch 版本：2.6+ 默认 weights_only=True
    try:
        state_dict = torch.load(args.weights, map_location="cpu", weights_only=True)
    except TypeError:
        state_dict = torch.load(args.weights, map_location="cpu")
    except Exception:
        state_dict = torch.load(args.weights, map_location="cpu", weights_only=False)

    if isinstance(state_dict, dict):
        if "state_dict" in state_dict:
            state_dict = state_dict["state_dict"]
        # 官方权重由 nn.DataParallel 保存，键名前缀为 "module."，需去掉
        if state_dict and all(key.startswith("module.") for key in state_dict):
            state_dict = {key[len("module."):]: value for key, value in state_dict.items()}

    model.load_state_dict(state_dict)
    model.eval()

    dummy_input = torch.randn(1, 3, 80, 80)
    torch.onnx.export(
        model,
        dummy_input,
        args.output,
        input_names=["input"],
        output_names=["output"],
        opset_version=args.opset,
        do_constant_folding=True,
    )

    print(f"exported: {args.output}")

    # 部分 torch 版本会把权重拆成 .onnx.data（external data），
    # OpenCV DNN 不支持外部数据文件，这里合并回单个 onnx。
    try:
        import onnx

        model_proto = onnx.load(args.output)
        onnx.save(model_proto, args.output, save_as_external_data=False)
        external_path = args.output + ".data"
        if os.path.exists(external_path):
            os.remove(external_path)
        size_kb = os.path.getsize(args.output) / 1024.0
        print(f"inlined external data, final size: {size_kb:.0f} KB")
    except Exception as exc:  # noqa: BLE001
        print(f"warning: failed to inline external data: {exc}")

    print("expected: input 1x3x80x80, output 1x3 logits")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())