/**
 * @file FrameUtils.h
 * @brief 采集帧的通用处理工具（目前只有旋转）
 *
 * 阅读提示：摄像头可能倒装，配置 camera/rotation=180 时在这里统一旋转。
 * 旋转发生在"采集线程"里、在投递给 UI 和推理之前，所以后面的代码看到的
 * 都是已经摆正的画面，不需要各自再处理旋转。
 */

#pragma once

#include <QImage>

/**
 * @brief 按角度旋转帧图像
 * @param imageRef 原始帧
 * @param rotationDegrees 旋转角度（0/90/180/270，其它值按 360 取模）
 * @return 旋转后的图像；角度为 0 时直接返回原图（QImage 隐式共享，无拷贝）
 */
QImage RotateFrame(const QImage &imageRef, int rotationDegrees);
