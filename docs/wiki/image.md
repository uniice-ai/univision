# 图像处理与模型调用

从 v1.0.0-alpha 之后的开发分支开始，按[原案第 5、7 章](../req/sources/original-plan.md)将图像、推理和检测拆成三个可单独链接的 CMake 目标。

| 目标 | 公共接口 | 职责 |
| --- | --- | --- |
| univision::image | [processor.h](../../univision/image/processor.h)、[image.h](../../univision/image/image.h) | 图像转换与张量预处理 |
| univision::inference | [engine.h](../../univision/inference/engine.h) | 加载 ONNX Runtime、TensorRT 或 RKNN 引擎，校验静态张量并执行推理 |
| univision::detection | [detector.h](../../univision/detection/detector.h) | YOLO 输入尺寸、检测框解码、类别内 NMS 和坐标还原 |

旧版 inference 下的 detector.h、image.h 和 opencv.h 仍可包含。使用 Detector 的调用方需改为链接 univision::detection，独立图像处理调用方链接 univision::image。请重新编译应用及 ROS 组件，勿混用旧动态库。

## 主机图像

开启 OpenCV 后，以下示例先裁剪原图，再等比缩放到有填充的画布。裁剪起点为左上角，宽高以像素计。超出原图范围时抛出异常。填充颜色由调用方给定。

```cpp
auto processor = uniice::vision::image::MakeOpenCvProcessor();
auto crop = processor->Crop(frame, {20, 10, {320, 240}});
auto padded = processor->Letterbox(crop, {640, 640}, 114);
```

输出拥有独立主机内存，保留采集键和接收时间。padded.content 记录原图有效区域。ConvertColor 支持输出 RGB8、BGR8 或 Gray8。NV12 与 NV21 输入必须使用偶数宽高，同一只读缓冲内明确描述两个不重叠平面的字节偏移、跨度和长度。此接口未实现 DMA-BUF。

启用 `UNIVISION_WITH_CUDA=ON` 并映射 GPU 后，将示例中的 `MakeOpenCvProcessor()` 换成 `MakeCudaProcessor()` 即可使用相同接口。裁剪只上传选区，缩放、填充和 BGR 转 RGB 或灰度在设备上执行。其他输入格式先在主机转换为 BGR。每次调用同步返回主机帧，详见[数据流与测试](../design/DES-0023.md)。

## 模型输入

在 channels 的每个通道中用 preprocess 选择图像处理方式，backend 单独选择推理引擎。以下示例使用同一个 ONNX 模型验证 CPU 与 CUDA 两条路径，需要启用 UNIVISION_WITH_CUDA 和 UNIVISION_WITH_ONNX 的镜像并映射 GPU。

```yaml
logging: {level: debug, file: {enabled: false}}
channels:
  - id: 0
    source: {type: image, path: dataset/images/bus.jpg}
    backend: onnx
    preprocess: cpu
    model: model/yolov8n.onnx
  - id: 1
    source: {type: image, path: dataset/images/bus.jpg}
    backend: onnx
    preprocess: cuda
    model: model/yolov8n.onnx
```

| preprocess | 条件和行为 |
| --- | --- |
| auto | 默认值。优先使用编译时启用的 CUDA 或 RGA，否则使用 CPU |
| cpu | 在 CUDA 或 RGA 构建中也能显式使用主机路径。带 OpenCV 时使用线性缩放，最小构建使用最近邻 |
| cuda | 要求 CUDA 构建及可用设备。主机解码和颜色转换后，融合缩放、填充、归一化与通道重排，再回传主机 |
| rga | 要求 RGA 构建及板端运行环境。RGA 负责 RGB 缩放，主机负责通道重排和归一化 |

未编译的显式选项和未知名称会导致初始化失败。auto 按构建选项选择，运行时设备失败不会切换到其他实现。不同插值实现可能存在舍入差异。

[张量接口](../../univision/image/image.h)接受填充值、缩放系数和通道排列。例如传入 `{0, 1.f, false}` 得到黑色填充、按 RGB HWC 排列的 0 到 255 浮点值。YOLOv8 默认使用 `{114, 1.f / 255, true}`。原有三参数 image::Prepare 保持此默认行为。[组件注入示例](../design/DES-0021.md)。
