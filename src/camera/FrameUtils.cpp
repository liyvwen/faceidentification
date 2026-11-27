/**
 * @file FrameUtils.cpp
 * @brief 采集帧的通用处理工具实现
 */

#include "camera/FrameUtils.h"

#include <QTransform>

/**
 * @brief 旋转帧图像
 *
 * 0° 原样返回；180° 用镜像翻转（比通用仿射变换快得多）；
 * 90°/270° 用 QTransform::rotate。
 */
QImage RotateFrame(const QImage &imageRef, int rotationDegrees)
{
    if (imageRef.isNull()) {
        return imageRef;
    }

    // 把任意角度归一化到 [0, 359]，负角度也能正确处理
    const int normalized = ((rotationDegrees % 360) + 360) % 360;
    if (normalized == 0) {
        return imageRef;
    }

    if (normalized == 180) {
        // 180° 等价于水平+垂直翻转，比通用仿射变换快
        return imageRef.mirrored(true, true);
    }

    return imageRef.transformed(QTransform().rotate(static_cast<qreal>(normalized)));
}
