# models

模型文件不纳入版本库，请从官方地址下载后放到本目录。

| 文件 | 用途 | 来源 |
| --- | --- | --- |
| `face_detection_yunet_2023mar.onnx` | 人脸检测（M2） | https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet |
| `face_recognition_sface_2021dec.onnx` | 人脸特征（M3） | https://github.com/opencv/opencv_zoo/tree/main/models/face_recognition_sface |
| `object_detection_nanodet_2022nov.onnx` | 人体检测闸门（M4） | https://github.com/opencv/opencv_zoo/tree/main/models/object_detection_nanodet |
| `minifasnet_v2.onnx` | 活体防伪（M9） | https://github.com/minivision-ai/Silent-Face-Anti-Spoofing（需自行导出 ONNX，见 `tools/export_minifasnet_onnx.py`） |

下载后请核对文件大小，避免误用 Git LFS 指针文件或截断文件。